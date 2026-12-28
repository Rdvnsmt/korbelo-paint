#include "PaintDocument.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <queue>

namespace kp {

namespace {

inline uint64_t packTileKey(int tx, int ty) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(tx)) << 32) |
           static_cast<uint64_t>(static_cast<uint32_t>(ty));
}

inline void computeBary2D(
    float px, float py,
    const Vec2& a, const Vec2& b, const Vec2& c,
    float& w0, float& w1, float& w2
) {
    float denom = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
    if (std::fabs(denom) < 1e-10f) {
        w0 = w1 = w2 = -1.0f;
        return;
    }
    float inv = 1.0f / denom;
    w0 = ((b.y - c.y) * (px - c.x) + (c.x - b.x) * (py - c.y)) * inv;
    w1 = ((c.y - a.y) * (px - c.x) + (a.x - c.x) * (py - c.y)) * inv;
    w2 = 1.0f - w0 - w1;
}

} // namespace

void PaintDocument::init(
    int width,
    int height,
    const PaintMesh& mesh,
    const std::vector<uint8_t>* bakedBaseColorRgba,
    const std::vector<uint8_t>* bakedMetalRoughRgba,
    const std::vector<uint8_t>* bakedNormalRgba,
    const std::vector<uint8_t>* bakedEmissiveRgba
) {
    width_ = width;
    height_ = height;
    padRadius_ = (width >= 2048) ? 10 : 6;
    nextLayerId_ = 1;
    layers_.clear();
    undoStack_.clear();
    redoStack_.clear();
    strokeActive_ = false;
    strokeTileIndex_.clear();
    importedNormalRgba_.clear();
    importedEmissiveRgba_.clear();

    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    compBaseColor_.assign(pxCount * 4u, 200u);
    compMetalRough_.assign(pxCount * 4u, 255u);

    buildSeamMap(mesh);

    // Base layer
    PaintLayer base;
    base.id = nextLayerId_++;
    base.name = "Base";
    base.visible = true;
    base.opacity = 1.0f;
    base.baseColor.assign(pxCount * 4u, 0u);
    base.roughness.assign(pxCount * 2u, 0u);
    base.metallic.assign(pxCount * 2u, 0u);

    const uint8_t defR = static_cast<uint8_t>(clampf(mesh.baseColorFactor.x * 255.0f, 0.0f, 255.0f));
    const uint8_t defG = static_cast<uint8_t>(clampf(mesh.baseColorFactor.y * 255.0f, 0.0f, 255.0f));
    const uint8_t defB = static_cast<uint8_t>(clampf(mesh.baseColorFactor.z * 255.0f, 0.0f, 255.0f));
    const uint8_t defRough = static_cast<uint8_t>(clampf(mesh.roughnessFactor * 255.0f, 10.0f, 255.0f));
    const uint8_t defMetal = static_cast<uint8_t>(clampf(mesh.metallicFactor * 255.0f, 0.0f, 255.0f));

    const bool hasBaked = bakedBaseColorRgba && bakedBaseColorRgba->size() == pxCount * 4u;
    const bool hasBakedMr = bakedMetalRoughRgba && bakedMetalRoughRgba->size() == pxCount * 4u;
    for (size_t i = 0; i < pxCount; ++i) {
        if (hasBaked && (*bakedBaseColorRgba)[i * 4u + 3u] > 0u) {
            base.baseColor[i * 4u + 0u] = (*bakedBaseColorRgba)[i * 4u + 0u];
            base.baseColor[i * 4u + 1u] = (*bakedBaseColorRgba)[i * 4u + 1u];
            base.baseColor[i * 4u + 2u] = (*bakedBaseColorRgba)[i * 4u + 2u];
            base.baseColor[i * 4u + 3u] = 255u;
        } else {
            base.baseColor[i * 4u + 0u] = defR;
            base.baseColor[i * 4u + 1u] = defG;
            base.baseColor[i * 4u + 2u] = defB;
            base.baseColor[i * 4u + 3u] = 255u;
        }
        if (hasBakedMr && (*bakedMetalRoughRgba)[i * 4u + 3u] > 0u) {
            base.roughness[i * 2u + 0u] = std::max<uint8_t>(10u, (*bakedMetalRoughRgba)[i * 4u + 1u]);
            base.metallic[i * 2u + 0u] = (*bakedMetalRoughRgba)[i * 4u + 2u];
        } else {
            base.roughness[i * 2u + 0u] = defRough;
            base.metallic[i * 2u + 0u] = defMetal;
        }
        base.roughness[i * 2u + 1u] = 255u;
        base.metallic[i * 2u + 1u] = 255u;
    }

    if (bakedNormalRgba && bakedNormalRgba->size() == pxCount * 4u) {
        importedNormalRgba_.resize(pxCount * 4u);
        for (size_t i = 0; i < pxCount; ++i) {
            const size_t o = i * 4u;
            if ((*bakedNormalRgba)[o + 3u] > 0u) {
                importedNormalRgba_[o + 0u] = (*bakedNormalRgba)[o + 0u];
                importedNormalRgba_[o + 1u] = (*bakedNormalRgba)[o + 1u];
                importedNormalRgba_[o + 2u] = (*bakedNormalRgba)[o + 2u];
            } else {
                importedNormalRgba_[o + 0u] = 128u;
                importedNormalRgba_[o + 1u] = 128u;
                importedNormalRgba_[o + 2u] = 255u;
            }
            importedNormalRgba_[o + 3u] = 255u;
        }
    }

    if (bakedEmissiveRgba && bakedEmissiveRgba->size() == pxCount * 4u) {
        importedEmissiveRgba_.resize(pxCount * 4u);
        for (size_t i = 0; i < pxCount; ++i) {
            const size_t o = i * 4u;
            if ((*bakedEmissiveRgba)[o + 3u] > 0u) {
                importedEmissiveRgba_[o + 0u] = (*bakedEmissiveRgba)[o + 0u];
                importedEmissiveRgba_[o + 1u] = (*bakedEmissiveRgba)[o + 1u];
                importedEmissiveRgba_[o + 2u] = (*bakedEmissiveRgba)[o + 2u];
            } else {
                importedEmissiveRgba_[o + 0u] = 0u;
                importedEmissiveRgba_[o + 1u] = 0u;
                importedEmissiveRgba_[o + 2u] = 0u;
            }
            importedEmissiveRgba_[o + 3u] = 255u;
        }
    }

    layers_.push_back(std::move(base));
    activeLayerIdx_ = 0;

    // Add a clean transparent paint layer on top ready for S Pen strokes
    PaintLayer top;
    top.id = nextLayerId_++;
    top.name = "Layer 1";
    top.visible = true;
    top.opacity = 1.0f;
    top.baseColor.assign(pxCount * 4u, 0u);
    top.roughness.assign(pxCount * 2u, 0u);
    top.metallic.assign(pxCount * 2u, 0u);
    layers_.push_back(std::move(top));
    activeLayerIdx_ = 1;

    compositeFull();
}

void PaintDocument::buildSeamMap(const PaintMesh& mesh) {
    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    islandMask_.assign(pxCount, 0u);
    nearestIslandIdx_.assign(pxCount, -1);

    const size_t triCount = mesh.triangleCount();
    for (size_t ti = 0; ti < triCount; ++ti) {
        const Vec2& uv0 = mesh.vertices[mesh.indices[ti * 3 + 0]].uv;
        const Vec2& uv1 = mesh.vertices[mesh.indices[ti * 3 + 1]].uv;
        const Vec2& uv2 = mesh.vertices[mesh.indices[ti * 3 + 2]].uv;

        Vec2 p0{uv0.x * width_, uv0.y * height_};
        Vec2 p1{uv1.x * width_, uv1.y * height_};
        Vec2 p2{uv2.x * width_, uv2.y * height_};

        int x0 = std::clamp(static_cast<int>(std::floor(std::min({p0.x, p1.x, p2.x}))) - 1, 0, width_ - 1);
        int x1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.x, p1.x, p2.x}))) + 1, 0, width_ - 1);
        int y0 = std::clamp(static_cast<int>(std::floor(std::min({p0.y, p1.y, p2.y}))) - 1, 0, height_ - 1);
        int y1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.y, p1.y, p2.y}))) + 1, 0, height_ - 1);

        for (int y = y0; y <= y1; ++y) {
            float py = y + 0.5f;
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f;
                float w0, w1, w2;
                computeBary2D(px, py, p0, p1, p2, w0, w1, w2);
                if (w0 >= -0.02f && w1 >= -0.02f && w2 >= -0.02f) {
                    islandMask_[static_cast<size_t>(y) * width_ + x] = 1u;
                }
            }
        }
    }

    // Multi-source BFS from UV island boundary pixels outward up to padRadius_
    struct BfsNode { int x; int y; int src; uint8_t dist; };
    std::queue<BfsNode> q;

    const int dx[4] = {-1, 1, 0, 0};
    const int dy[4] = {0, 0, -1, 1};

    for (int y = 0; y < height_; ++y) {
        for (int x = 0; x < width_; ++x) {
            size_t idx = static_cast<size_t>(y) * width_ + x;
            if (!islandMask_[idx]) continue;
            bool isBorder = false;
            for (int d = 0; d < 4; ++d) {
                int nx = x + dx[d];
                int ny = y + dy[d];
                if (nx >= 0 && nx < width_ && ny >= 0 && ny < height_) {
                    if (!islandMask_[static_cast<size_t>(ny) * width_ + nx]) {
                        isBorder = true;
                        break;
                    }
                }
            }
            if (isBorder) {
                q.push({x, y, static_cast<int>(idx), 0});
            }
        }
    }

    while (!q.empty()) {
        BfsNode cur = q.front();
        q.pop();
        if (cur.dist >= padRadius_) continue;
        for (int d = 0; d < 4; ++d) {
            int nx = cur.x + dx[d];
            int ny = cur.y + dy[d];
            if (nx < 0 || nx >= width_ || ny < 0 || ny >= height_) continue;
            size_t nidx = static_cast<size_t>(ny) * width_ + nx;
            if (islandMask_[nidx] || nearestIslandIdx_[nidx] >= 0) continue;
            nearestIslandIdx_[nidx] = cur.src;
            q.push({nx, ny, cur.src, static_cast<uint8_t>(cur.dist + 1)});
        }
    }
}

uint32_t PaintDocument::activeLayerId() const {
    if (activeLayerIdx_ < 0 || activeLayerIdx_ >= static_cast<int>(layers_.size())) return 0;
    return layers_[activeLayerIdx_].id;
}

PaintLayer* PaintDocument::activeLayer() {
    if (activeLayerIdx_ < 0 || activeLayerIdx_ >= static_cast<int>(layers_.size())) return nullptr;
    return &layers_[activeLayerIdx_];
}

const PaintLayer* PaintDocument::activeLayer() const {
    if (activeLayerIdx_ < 0 || activeLayerIdx_ >= static_cast<int>(layers_.size())) return nullptr;
    return &layers_[activeLayerIdx_];
}

int PaintDocument::findLayerIndex(uint32_t id) const {
    for (size_t i = 0; i < layers_.size(); ++i) {
        if (layers_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

std::vector<LayerSummary> PaintDocument::getLayerSummaries() const {
    std::vector<LayerSummary> list;
    list.reserve(layers_.size());
    for (int i = static_cast<int>(layers_.size()) - 1; i >= 0; --i) {
        LayerSummary s;
        s.id = layers_[i].id;
        s.name = layers_[i].name;
        s.visible = layers_[i].visible;
        s.opacity = layers_[i].opacity;
        s.active = (i == activeLayerIdx_);
        list.push_back(std::move(s));
    }
    return list;
}

bool PaintDocument::addLayer(const std::string& name) {
    if (static_cast<int>(layers_.size()) >= kMaxLayers) return false;
    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    PaintLayer nl;
    nl.id = nextLayerId_++;
    nl.name = name.empty() ? ("Layer " + std::to_string(nl.id - 1)) : name;
    nl.visible = true;
    nl.opacity = 1.0f;
    nl.baseColor.assign(pxCount * 4u, 0u);
    nl.roughness.assign(pxCount * 2u, 0u);
    nl.metallic.assign(pxCount * 2u, 0u);

    size_t insertPos = static_cast<size_t>(std::clamp(activeLayerIdx_ + 1, 0, static_cast<int>(layers_.size())));
    UndoRecord rec;
    rec.kind = UndoRecord::Kind::LayerAdd;
    rec.layerId = nl.id;
    rec.layerPos = insertPos;
    layers_.insert(layers_.begin() + static_cast<ptrdiff_t>(insertPos), std::move(nl));
    activeLayerIdx_ = static_cast<int>(insertPos);
    pushUndo(std::move(rec));
    return true;
}

bool PaintDocument::deleteLayer(uint32_t id) {
    if (layers_.size() <= 1) return false;
    int idx = findLayerIndex(id);
    if (idx < 0) return false;

    UndoRecord rec;
    rec.kind = UndoRecord::Kind::LayerDelete;
    rec.layerId = id;
    rec.layerPos = static_cast<size_t>(idx);
    rec.deletedOrAddedLayer = std::move(layers_[idx]);
    layers_.erase(layers_.begin() + idx);
    if (activeLayerIdx_ >= static_cast<int>(layers_.size())) {
        activeLayerIdx_ = static_cast<int>(layers_.size()) - 1;
    }
    pushUndo(std::move(rec));
    compositeFull();
    return true;
}

bool PaintDocument::setLayerVisible(uint32_t id, bool visible) {
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    if (layers_[idx].visible == visible) return true;
    layers_[idx].visible = visible;
    compositeFull();
    return true;
}

bool PaintDocument::setLayerOpacity(uint32_t id, float opacity) {
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    layers_[idx].opacity = clampf(opacity, 0.0f, 1.0f);
    compositeFull();
    return true;
}

bool PaintDocument::setActiveLayer(uint32_t id) {
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    activeLayerIdx_ = idx;
    return true;
}

DirtyRect PaintDocument::fillActiveLayer(
    uint8_t r, uint8_t g, uint8_t b,
    uint8_t rough, uint8_t metal,
    float opacity,
    bool paintColor, bool paintRough, bool paintMetal
) {
    DirtyRect dirty;
    PaintLayer* layer = activeLayer();
    if (!layer || (!paintColor && !paintRough && !paintMetal)) return dirty;

    float a = clampf(opacity, 0.0f, 1.0f);
    beginStroke();
    int tilesX = (width_ + kTileSize - 1) / kTileSize;
    int tilesY = (height_ + kTileSize - 1) / kTileSize;
    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            touchTileForPixel(tx * kTileSize, ty * kTileSize);
        }
    }

    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    for (size_t i = 0; i < pxCount; ++i) {
        if (!islandMask_[i]) continue;
        if (paintColor) {
            size_t o = i * 4u;
            float dstA = layer->baseColor[o + 3u] / 255.0f;
            float outA = a + dstA * (1.0f - a);
            if (outA > 1e-4f) {
                layer->baseColor[o + 0u] = static_cast<uint8_t>(clampf((r * a + layer->baseColor[o + 0u] * dstA * (1.0f - a)) / outA, 0.0f, 255.0f));
                layer->baseColor[o + 1u] = static_cast<uint8_t>(clampf((g * a + layer->baseColor[o + 1u] * dstA * (1.0f - a)) / outA, 0.0f, 255.0f));
                layer->baseColor[o + 2u] = static_cast<uint8_t>(clampf((b * a + layer->baseColor[o + 2u] * dstA * (1.0f - a)) / outA, 0.0f, 255.0f));
                layer->baseColor[o + 3u] = static_cast<uint8_t>(clampf(outA * 255.0f, 0.0f, 255.0f));
            }
        }
        if (paintRough) {
            size_t o = i * 2u;
            float dstA = layer->roughness[o + 1u] / 255.0f;
            float outA = a + dstA * (1.0f - a);
            if (outA > 1e-4f) {
                layer->roughness[o + 0u] = static_cast<uint8_t>(clampf((rough * a + layer->roughness[o + 0u] * dstA * (1.0f - a)) / outA, 0.0f, 255.0f));
                layer->roughness[o + 1u] = static_cast<uint8_t>(clampf(outA * 255.0f, 0.0f, 255.0f));
            }
        }
        if (paintMetal) {
            size_t o = i * 2u;
            float dstA = layer->metallic[o + 1u] / 255.0f;
            float outA = a + dstA * (1.0f - a);
            if (outA > 1e-4f) {
                layer->metallic[o + 0u] = static_cast<uint8_t>(clampf((metal * a + layer->metallic[o + 0u] * dstA * (1.0f - a)) / outA, 0.0f, 255.0f));
                layer->metallic[o + 1u] = static_cast<uint8_t>(clampf(outA * 255.0f, 0.0f, 255.0f));
            }
        }
    }

    endStroke();
    return compositeFull();
}

void PaintDocument::captureTile(const PaintLayer& layer, int tx, int ty, TileSnapshot& out) const {
    int x0 = tx * kTileSize;
    int y0 = ty * kTileSize;
    int w = std::min(kTileSize, width_ - x0);
    int h = std::min(kTileSize, height_ - y0);
    out.tx = tx;
    out.ty = ty;
    out.w = w;
    out.h = h;
    out.color.resize(static_cast<size_t>(w) * h * 4u);
    out.rough.resize(static_cast<size_t>(w) * h * 2u);
    out.metal.resize(static_cast<size_t>(w) * h * 2u);

    for (int row = 0; row < h; ++row) {
        size_t srcIdx = static_cast<size_t>(y0 + row) * width_ + x0;
        std::memcpy(&out.color[static_cast<size_t>(row) * w * 4u], &layer.baseColor[srcIdx * 4u], static_cast<size_t>(w) * 4u);
        std::memcpy(&out.rough[static_cast<size_t>(row) * w * 2u], &layer.roughness[srcIdx * 2u], static_cast<size_t>(w) * 2u);
        std::memcpy(&out.metal[static_cast<size_t>(row) * w * 2u], &layer.metallic[srcIdx * 2u], static_cast<size_t>(w) * 2u);
    }
}

void PaintDocument::applyTile(PaintLayer& layer, const TileSnapshot& snap) const {
    int x0 = snap.tx * kTileSize;
    int y0 = snap.ty * kTileSize;
    for (int row = 0; row < snap.h; ++row) {
        size_t dstIdx = static_cast<size_t>(y0 + row) * width_ + x0;
        std::memcpy(&layer.baseColor[dstIdx * 4u], &snap.color[static_cast<size_t>(row) * snap.w * 4u], static_cast<size_t>(snap.w) * 4u);
        std::memcpy(&layer.roughness[dstIdx * 2u], &snap.rough[static_cast<size_t>(row) * snap.w * 2u], static_cast<size_t>(snap.w) * 2u);
        std::memcpy(&layer.metallic[dstIdx * 2u], &snap.metal[static_cast<size_t>(row) * snap.w * 2u], static_cast<size_t>(snap.w) * 2u);
    }
}

void PaintDocument::beginStroke() {
    PaintLayer* layer = activeLayer();
    if (!layer) return;
    strokeActive_ = true;
    activeStroke_ = UndoRecord{};
    activeStroke_.kind = UndoRecord::Kind::StrokeTiles;
    activeStroke_.layerId = layer->id;
    strokeTileIndex_.clear();
}

void PaintDocument::touchTileForPixel(int x, int y) {
    if (!strokeActive_) return;
    PaintLayer* layer = activeLayer();
    if (!layer || x < 0 || x >= width_ || y < 0 || y >= height_) return;
    int tx = x / kTileSize;
    int ty = y / kTileSize;
    uint64_t key = packTileKey(tx, ty);
    if (strokeTileIndex_.find(key) != strokeTileIndex_.end()) return;

    TileSnapshot snap;
    captureTile(*layer, tx, ty, snap);
    strokeTileIndex_[key] = activeStroke_.beforeTiles.size();
    activeStroke_.beforeTiles.push_back(std::move(snap));
}

void PaintDocument::touchTilesInRect(int x0, int y0, int x1, int y1) {
    if (!strokeActive_) return;
    PaintLayer* layer = activeLayer();
    if (!layer) return;
    int cx0 = std::clamp(x0, 0, width_ - 1);
    int cy0 = std::clamp(y0, 0, height_ - 1);
    int cx1 = std::clamp(x1, 0, width_ - 1);
    int cy1 = std::clamp(y1, 0, height_ - 1);
    int tx0 = cx0 / kTileSize;
    int ty0 = cy0 / kTileSize;
    int tx1 = cx1 / kTileSize;
    int ty1 = cy1 / kTileSize;
    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            uint64_t key = packTileKey(tx, ty);
            if (strokeTileIndex_.find(key) != strokeTileIndex_.end()) continue;
            TileSnapshot snap;
            captureTile(*layer, tx, ty, snap);
            strokeTileIndex_[key] = activeStroke_.beforeTiles.size();
            activeStroke_.beforeTiles.push_back(std::move(snap));
        }
    }
}

void PaintDocument::endStroke() {
    if (!strokeActive_) return;
    strokeActive_ = false;
    strokeTileIndex_.clear();
    if (activeStroke_.beforeTiles.empty()) return;

    int idx = findLayerIndex(activeStroke_.layerId);
    if (idx < 0) return;
    const PaintLayer& layer = layers_[idx];
    activeStroke_.afterTiles.reserve(activeStroke_.beforeTiles.size());
    for (const auto& bt : activeStroke_.beforeTiles) {
        TileSnapshot at;
        captureTile(layer, bt.tx, bt.ty, at);
        activeStroke_.afterTiles.push_back(std::move(at));
    }
    pushUndo(std::move(activeStroke_));
}

void PaintDocument::pushUndo(UndoRecord&& rec) {
    redoStack_.clear();
    undoStack_.push_back(std::move(rec));
    if (undoStack_.size() > kMaxUndoSteps) {
        undoStack_.erase(undoStack_.begin());
    }
}

DirtyRect PaintDocument::expandTilesDirtyRect(const std::vector<TileSnapshot>& tiles) const {
    DirtyRect d;
    for (const auto& t : tiles) {
        int x0 = t.tx * kTileSize;
        int y0 = t.ty * kTileSize;
        d.expand(x0, y0, width_, height_);
        d.expand(x0 + t.w - 1, y0 + t.h - 1, width_, height_);
    }
    return d;
}

bool PaintDocument::undo(DirtyRect& outDirty) {
    outDirty.clear();
    if (undoStack_.empty()) return false;
    UndoRecord rec = std::move(undoStack_.back());
    undoStack_.pop_back();

    if (rec.kind == UndoRecord::Kind::StrokeTiles) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            for (const auto& snap : rec.beforeTiles) {
                applyTile(layers_[idx], snap);
            }
            outDirty = compositeDirtyRect(expandTilesDirtyRect(rec.beforeTiles));
        }
    } else if (rec.kind == UndoRecord::Kind::LayerAdd) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            rec.deletedOrAddedLayer = std::move(layers_[idx]);
            layers_.erase(layers_.begin() + idx);
            activeLayerIdx_ = std::clamp(activeLayerIdx_, 0, static_cast<int>(layers_.size()) - 1);
            outDirty = compositeFull();
        }
    } else if (rec.kind == UndoRecord::Kind::LayerDelete) {
        size_t pos = std::min(rec.layerPos, layers_.size());
        layers_.insert(layers_.begin() + static_cast<ptrdiff_t>(pos), std::move(rec.deletedOrAddedLayer));
        activeLayerIdx_ = static_cast<int>(pos);
        outDirty = compositeFull();
    }

    redoStack_.push_back(std::move(rec));
    return true;
}

bool PaintDocument::redo(DirtyRect& outDirty) {
    outDirty.clear();
    if (redoStack_.empty()) return false;
    UndoRecord rec = std::move(redoStack_.back());
    redoStack_.pop_back();

    if (rec.kind == UndoRecord::Kind::StrokeTiles) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            for (const auto& snap : rec.afterTiles) {
                applyTile(layers_[idx], snap);
            }
            outDirty = compositeDirtyRect(expandTilesDirtyRect(rec.afterTiles));
        }
    } else if (rec.kind == UndoRecord::Kind::LayerAdd) {
        size_t pos = std::min(rec.layerPos, layers_.size());
        layers_.insert(layers_.begin() + static_cast<ptrdiff_t>(pos), std::move(rec.deletedOrAddedLayer));
        activeLayerIdx_ = static_cast<int>(pos);
        outDirty = compositeFull();
    } else if (rec.kind == UndoRecord::Kind::LayerDelete) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            rec.deletedOrAddedLayer = std::move(layers_[idx]);
            layers_.erase(layers_.begin() + idx);
            activeLayerIdx_ = std::clamp(activeLayerIdx_, 0, static_cast<int>(layers_.size()) - 1);
            outDirty = compositeFull();
        }
    }

    undoStack_.push_back(std::move(rec));
    return true;
}

void PaintDocument::applyDilationInRect(int x0, int y0, int x1, int y1) {
    for (int y = y0; y <= y1; ++y) {
        size_t row = static_cast<size_t>(y) * width_;
        for (int x = x0; x <= x1; ++x) {
            size_t idx = row + x;
            if (islandMask_[idx]) continue;
            int src = nearestIslandIdx_[idx];
            if (src >= 0) {
                size_t dstOff = idx * 4u;
                size_t srcOff = static_cast<size_t>(src) * 4u;
                compBaseColor_[dstOff + 0u] = compBaseColor_[srcOff + 0u];
                compBaseColor_[dstOff + 1u] = compBaseColor_[srcOff + 1u];
                compBaseColor_[dstOff + 2u] = compBaseColor_[srcOff + 2u];
                compBaseColor_[dstOff + 3u] = 255u;

                compMetalRough_[dstOff + 0u] = 255u;
                compMetalRough_[dstOff + 1u] = compMetalRough_[srcOff + 1u];
                compMetalRough_[dstOff + 2u] = compMetalRough_[srcOff + 2u];
                compMetalRough_[dstOff + 3u] = 255u;
            }
        }
    }
}

DirtyRect PaintDocument::compositeDirtyRect(const DirtyRect& dirty) {
    DirtyRect out;
    if (!dirty.valid || width_ <= 0 || height_ <= 0) return out;

    int x0 = std::clamp(dirty.x0, 0, width_ - 1);
    int y0 = std::clamp(dirty.y0, 0, height_ - 1);
    int x1 = std::clamp(dirty.x1, 0, width_ - 1);
    int y1 = std::clamp(dirty.y1, 0, height_ - 1);

    // Pre-collect visible layers once to avoid branching over hidden layers per pixel
    std::vector<const PaintLayer*> visLayers;
    visLayers.reserve(layers_.size());
    for (const auto& layer : layers_) {
        if (layer.visible && layer.opacity > 0.001f) {
            visLayers.push_back(&layer);
        }
    }

    for (int y = y0; y <= y1; ++y) {
        size_t row = static_cast<size_t>(y) * width_;
        for (int x = x0; x <= x1; ++x) {
            size_t idx = row + x;
            float cr = 0.72f * 255.0f, cg = 0.74f * 255.0f, cb = 0.78f * 255.0f;
            float rough = 0.55f * 255.0f;
            float metal = 0.0f;

            for (const PaintLayer* lp : visLayers) {
                float lop = lp->opacity;

                size_t co = idx * 4u;
                uint8_t caByte = lp->baseColor[co + 3u];
                if (caByte > 0u) {
                    float ca = (caByte / 255.0f) * lop;
                    if (ca >= 0.996f) {
                        cr = lp->baseColor[co + 0u];
                        cg = lp->baseColor[co + 1u];
                        cb = lp->baseColor[co + 2u];
                    } else {
                        float inv = 1.0f - ca;
                        cr = lp->baseColor[co + 0u] * ca + cr * inv;
                        cg = lp->baseColor[co + 1u] * ca + cg * inv;
                        cb = lp->baseColor[co + 2u] * ca + cb * inv;
                    }
                }

                size_t ro = idx * 2u;
                uint8_t raByte = lp->roughness[ro + 1u];
                if (raByte > 0u) {
                    float ra = (raByte / 255.0f) * lop;
                    rough = (ra >= 0.996f) ? static_cast<float>(lp->roughness[ro + 0u])
                                           : (lp->roughness[ro + 0u] * ra + rough * (1.0f - ra));
                }

                uint8_t maByte = lp->metallic[ro + 1u];
                if (maByte > 0u) {
                    float ma = (maByte / 255.0f) * lop;
                    metal = (ma >= 0.996f) ? static_cast<float>(lp->metallic[ro + 0u])
                                           : (lp->metallic[ro + 0u] * ma + metal * (1.0f - ma));
                }
            }

            size_t o = idx * 4u;
            compBaseColor_[o + 0u] = static_cast<uint8_t>(clampf(cr, 0.0f, 255.0f));
            compBaseColor_[o + 1u] = static_cast<uint8_t>(clampf(cg, 0.0f, 255.0f));
            compBaseColor_[o + 2u] = static_cast<uint8_t>(clampf(cb, 0.0f, 255.0f));
            compBaseColor_[o + 3u] = 255u;

            // glTF metallicRoughnessTexture: G=Roughness, B=Metallic
            compMetalRough_[o + 0u] = 255u;
            compMetalRough_[o + 1u] = static_cast<uint8_t>(clampf(rough, 0.0f, 255.0f));
            compMetalRough_[o + 2u] = static_cast<uint8_t>(clampf(metal, 0.0f, 255.0f));
            compMetalRough_[o + 3u] = 255u;
        }
    }

    int px0 = std::clamp(x0 - padRadius_, 0, width_ - 1);
    int py0 = std::clamp(y0 - padRadius_, 0, height_ - 1);
    int px1 = std::clamp(x1 + padRadius_, 0, width_ - 1);
    int py1 = std::clamp(y1 + padRadius_, 0, height_ - 1);

    applyDilationInRect(px0, py0, px1, py1);
    out.expand(px0, py0, width_, height_);
    out.expand(px1, py1, width_, height_);
    return out;
}

DirtyRect PaintDocument::compositeFull() {
    DirtyRect full;
    if (width_ <= 0 || height_ <= 0) return full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);
    return compositeDirtyRect(full);
}

} // namespace kp
