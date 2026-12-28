#include "PaintEngine.h"

#include "GlbExporter.h"
#include "ModelLoader.h"
#include "SmartUV.h"

#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace kp {

namespace {

inline float smoothstepf(float edge0, float edge1, float x) {
    float t = clampf((x - edge0) / std::max(edge1 - edge0, 1e-5f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline void bary2D(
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

PaintEngine::PaintEngine() {
    mesh_ = createStarterModel();
    bvh_.build(mesh_);
    buildPartIslandsLocked();
    doc_.init(1024, 1024, mesh_, nullptr);
    cachedLayers_ = doc_.getLayerSummaries();
    metaActiveLayerId_ = doc_.activeLayerId();
    metaNextLayerId_ = static_cast<uint32_t>(doc_.layerCount()) + 1u;
    meshDirty_ = true;
    texFullDirty_ = true;
    gpuNeedsSync_ = true;
}

void PaintEngine::initGL() {
    std::lock_guard<std::mutex> lock(mutex_);
    glReady_ = renderer_.init();
    if (glReady_) {
        renderer_.setClearColor(bgR_, bgG_, bgB_);
        renderer_.uploadMesh(mesh_);
        meshDirty_ = false;
        gpu_.init();
        if (useGpuEngine_ && gpu_.isReady()) {
            gpu_.syncFromDocument(doc_, false);
            gpu_.buildGpuUvMask(renderer_.meshVao(), renderer_.indexCount());
            cachedLayers_ = gpu_.getLayerSummaries();
            gpuNeedsSync_ = false;
            texFullDirty_ = false;
            texDirtyRect_.clear();
        } else {
            renderer_.uploadTexturesFull(doc_.width(), doc_.height(), doc_.compositeBaseColor(), doc_.compositeMetalRough());
            texFullDirty_ = false;
            texDirtyRect_.clear();
        }
    }
}

void PaintEngine::resize(int width, int height) {
    std::lock_guard<std::mutex> lock(mutex_);
    viewW_ = std::max(width, 1);
    viewH_ = std::max(height, 1);
}

void PaintEngine::drawFrame() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!glReady_) return;

    renderer_.setClearColor(bgR_, bgG_, bgB_);

    if (meshDirty_) {
        renderer_.uploadMesh(mesh_);
        meshDirty_ = false;
    }

    GLuint overrideBase = 0;
    GLuint overrideMR = 0;
    GLuint normalTex = 0;
    GLuint emissiveTex = 0;
    GLuint partMaskTex = 0;
    bool showPartMask = false;

    if (useGpuEngine_ && gpu_.isReady()) {
        if (gpuNeedsSync_) {
            gpu_.syncFromDocument(doc_, false);
            gpu_.buildGpuUvMask(renderer_.meshVao(), renderer_.indexCount());
            cachedLayers_ = gpu_.getLayerSummaries();
            gpuNeedsSync_ = false;
            texFullDirty_ = false;
            pendingCompositeDirty_.clear();
            texDirtyRect_.clear();
        }
        DirtyRect frameDirty;
        drainGpuQueueLocked(frameDirty);
        if (frameDirty.valid) {
            gpu_.compositeDirtyRect(frameDirty, GpuPaintPipeline::DilationMode::FastNoMip);
        }
        overrideBase = gpu_.displayBaseColorTex();
        overrideMR = gpu_.displayMetalRoughTex();
        normalTex = gpu_.displayNormalTex();
        emissiveTex = gpu_.displayEmissiveTex();
        partMaskTex = gpu_.partMaskTex();
        showPartMask = gpu_.isPartMaskActive();
    } else {
        if (pendingCompositeDirty_.valid && !texFullDirty_) {
            DirtyRect expanded = doc_.compositeDirtyRect(pendingCompositeDirty_);
            texDirtyRect_.expandRect(expanded, doc_.width(), doc_.height());
            pendingCompositeDirty_.clear();
        }
        if (texFullDirty_) {
            renderer_.uploadTexturesFull(doc_.width(), doc_.height(), doc_.compositeBaseColor(), doc_.compositeMetalRough());
            texFullDirty_ = false;
            pendingCompositeDirty_.clear();
            texDirtyRect_.clear();
        } else if (texDirtyRect_.valid) {
            renderer_.uploadTexturesSubRect(doc_.width(), texDirtyRect_, doc_.compositeBaseColor(), doc_.compositeMetalRough());
            texDirtyRect_.clear();
        }
    }

    renderer_.draw(
        viewW_, viewH_,
        getViewMat(), getProjMat(), getEyePos(),
        envRotationDeg_ * (kPi / 180.0f),
        exposure_,
        viewMode_,
        cursorValid_,
        cursorPos_,
        cursorNormal_,
        cursorWorldRadius_,
        overrideBase,
        overrideMR,
        envPreset_,
        normalTex,
        emissiveTex,
        partMaskTex,
        showPartMask
    );
}

void PaintEngine::destroyGL() {
    std::lock_guard<std::mutex> lock(mutex_);
    gpu_.destroy();
    renderer_.destroy();
    glReady_ = false;
}

Vec3 PaintEngine::getEyePos() const {
    float cp = std::cos(camPitch_);
    float sp = std::sin(camPitch_);
    float cy = std::cos(camYaw_);
    float sy = std::sin(camYaw_);
    return camTarget_ + Vec3{camDist_ * cp * sy, camDist_ * sp, camDist_ * cp * cy};
}

Mat4 PaintEngine::getViewMat() const {
    return Mat4::lookAt(getEyePos(), camTarget_, {0.0f, 1.0f, 0.0f});
}

Mat4 PaintEngine::getProjMat() const {
    float aspect = static_cast<float>(viewW_) / static_cast<float>(std::max(viewH_, 1));
    return Mat4::perspective(fovRad_, aspect, 0.05f, 100.0f);
}

Ray PaintEngine::screenToRay(float sx, float sy, const Mat4& invVp) const {
    float ndcX = (2.0f * sx / static_cast<float>(std::max(viewW_, 1))) - 1.0f;
    float ndcY = 1.0f - (2.0f * sy / static_cast<float>(std::max(viewH_, 1)));

    Vec3 pNear = invVp.transformPoint({ndcX, ndcY, -1.0f});
    Vec3 pFar = invVp.transformPoint({ndcX, ndcY, 1.0f});
    return {pNear, normalize(pFar - pNear)};
}

Ray PaintEngine::screenToRay(float sx, float sy) const {
    return screenToRay(sx, sy, (getProjMat() * getViewMat()).inverted());
}

float PaintEngine::screenPxToWorldRadius(float px, float hitDist) const {
    float halfH = std::max(static_cast<float>(viewH_) * 0.5f, 1.0f);
    float worldHalfHeight = std::tan(fovRad_ * 0.5f) * std::max(hitDist, 0.1f);
    return (px / halfH) * worldHalfHeight * 0.5f;
}

UvAnalysis PaintEngine::inspectModelBytes(const uint8_t* data, size_t size, const std::string& ext, std::string& outErr) {
    std::lock_guard<std::mutex> lock(mutex_);
    PaintMesh parsed;
    bool ok = false;
    std::string lower = ext;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "obj") {
        ok = loadObj(data, size, parsed, outErr);
    } else {
        ok = loadGlb(data, size, parsed, outErr);
    }
    if (!ok) {
        hasPendingModel_ = false;
        UvAnalysis fail;
        fail.reasonCode = -1;
        return fail;
    }
    pendingMesh_ = std::move(parsed);
    hasPendingModel_ = true;
    return analyzeUv(pendingMesh_);
}

std::vector<uint8_t> PaintEngine::getPendingEmbeddedTextureBytes(int kind) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!hasPendingModel_) return {};
    switch (kind) {
        case 1: return pendingMesh_.embeddedMetalRoughTexBytes;
        case 2: return pendingMesh_.embeddedNormalTexBytes;
        case 3: return pendingMesh_.embeddedEmissiveTexBytes;
        default: return pendingMesh_.embeddedBaseTexBytes;
    }
}

bool PaintEngine::finalizeImport(
    bool useAutoUv,
    bool bakeColors,
    int texResolution,
    const uint8_t* decodedTexRgba,
    int decodedTexW,
    int decodedTexH,
    int autoUvMode,
    const uint8_t* decodedMrRgba,
    int mrW,
    int mrH,
    const uint8_t* decodedNormRgba,
    int normW,
    int normH,
    const uint8_t* decodedEmRgba,
    int emW,
    int emH
) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!hasPendingModel_) return false;

    int res = (texResolution >= 2048) ? 2048 : 1024;
    texSize_ = res;
    PaintMesh imported = std::move(pendingMesh_);
    hasPendingModel_ = false;

    if (useAutoUv) {
        generateAutoUv(imported, res, autoUvMode);
    }

    std::vector<uint8_t> baked;
    std::vector<uint8_t> bakedMr;
    std::vector<uint8_t> bakedNorm;
    std::vector<uint8_t> bakedEm;
    const std::vector<uint8_t>* bakedPtr = nullptr;
    const std::vector<uint8_t>* bakedMrPtr = nullptr;
    const std::vector<uint8_t>* bakedNormPtr = nullptr;
    const std::vector<uint8_t>* bakedEmPtr = nullptr;
    if (bakeColors) {
        if (!useAutoUv && decodedTexRgba && decodedTexW > 0 && decodedTexH > 0) {
            const uint8_t defR = static_cast<uint8_t>(clampf(imported.baseColorFactor.x * 255.0f, 0.0f, 255.0f));
            const uint8_t defG = static_cast<uint8_t>(clampf(imported.baseColorFactor.y * 255.0f, 0.0f, 255.0f));
            const uint8_t defB = static_cast<uint8_t>(clampf(imported.baseColorFactor.z * 255.0f, 0.0f, 255.0f));
            bakeTextureToBuffer(
                imported, false, res, res,
                decodedTexRgba, decodedTexW, decodedTexH,
                imported.baseColorFactor.x, imported.baseColorFactor.y, imported.baseColorFactor.z,
                defR, defG, defB, false, 1.0f, baked
            );
            bakedPtr = &baked;
        } else if (useAutoUv || (decodedTexRgba && decodedTexW > 0 && decodedTexH > 0) || imported.hasVertexColor) {
            bakeBaseColorToBuffer(imported, res, res, decodedTexRgba, decodedTexW, decodedTexH, baked);
            bakedPtr = &baked;
        }

        if (decodedMrRgba && mrW > 0 && mrH > 0) {
            const uint8_t defRough = static_cast<uint8_t>(clampf(imported.roughnessFactor * 255.0f, 10.0f, 255.0f));
            const uint8_t defMetal = static_cast<uint8_t>(clampf(imported.metallicFactor * 255.0f, 0.0f, 255.0f));
            bakeTextureToBuffer(
                imported, useAutoUv, res, res,
                decodedMrRgba, mrW, mrH,
                1.0f, imported.roughnessFactor, imported.metallicFactor,
                255u, defRough, defMetal, false, 1.0f, bakedMr
            );
            bakedMrPtr = &bakedMr;
        }

        if (decodedNormRgba && normW > 0 && normH > 0) {
            bakeTextureToBuffer(
                imported, useAutoUv, res, res,
                decodedNormRgba, normW, normH,
                1.0f, 1.0f, 1.0f,
                128u, 128u, 255u, true, imported.normalScale, bakedNorm
            );
            bakedNormPtr = &bakedNorm;
        }

        if (decodedEmRgba && emW > 0 && emH > 0) {
            bakeTextureToBuffer(
                imported, useAutoUv, res, res,
                decodedEmRgba, emW, emH,
                imported.emissiveFactor.x, imported.emissiveFactor.y, imported.emissiveFactor.z,
                0u, 0u, 0u, false, 1.0f, bakedEm
            );
            bakedEmPtr = &bakedEm;
        }
    }

    __android_log_print(
        ANDROID_LOG_INFO, "KorbeloPaint",
        "finalizeImport %dx%d autoUv=%d base=%d mr=%d norm=%d em=%d",
        res, res, useAutoUv ? 1 : 0,
        bakedPtr ? 1 : 0, bakedMrPtr ? 1 : 0, bakedNormPtr ? 1 : 0, bakedEmPtr ? 1 : 0
    );

    mesh_ = std::move(imported);
    bvh_.build(mesh_);
    buildPartIslandsLocked();
    aoCurvBaked_ = false;
    partMaskActiveMeta_ = false;
    doc_.init(res, res, mesh_, bakedPtr, bakedMrPtr, bakedNormPtr, bakedEmPtr);
    cachedLayers_ = doc_.getLayerSummaries();
    metaActiveLayerId_ = doc_.activeLayerId();
    metaNextLayerId_ = static_cast<uint32_t>(doc_.layerCount()) + 1u;
    gpuQueue_.clear();

    camYaw_ = 0.6f;
    camPitch_ = 0.35f;
    camTarget_ = mesh_.bounds.center();
    camDist_ = std::max(mesh_.bounds.radius() * 3.1f, 1.8f);
    cursorValid_ = false;

    meshDirty_ = true;
    texFullDirty_ = true;
    texDirtyRect_.clear();
    gpuNeedsSync_ = true;
    autosaveModelDirty_ = true;
    return true;
}

void PaintEngine::orbit(float dx, float dy) {
    std::lock_guard<std::mutex> lock(mutex_);
    float step = 0.0075f * orbitSensitivity_;
    float sy = invertOrbitY_ ? -dy : dy;
    camYaw_ -= dx * step;
    camPitch_ = clampf(camPitch_ + sy * step, -1.48f, 1.48f);
}

void PaintEngine::setCameraOptions(float orbitSens, bool invertY) {
    std::lock_guard<std::mutex> lock(mutex_);
    orbitSensitivity_ = clampf(orbitSens, 0.5f, 2.0f);
    invertOrbitY_ = invertY;
}

void PaintEngine::pan(float dx, float dy) {
    std::lock_guard<std::mutex> lock(mutex_);
    Vec3 eye = getEyePos();
    Vec3 forward = normalize(camTarget_ - eye);
    Vec3 right = normalize(cross(forward, {0.0f, 1.0f, 0.0f}));
    Vec3 up = normalize(cross(right, forward));
    float scale = camDist_ * 0.0014f;
    camTarget_ -= right * (dx * scale);
    camTarget_ += up * (dy * scale);
}

void PaintEngine::zoom(float scaleFactor) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (scaleFactor > 0.01f && std::isfinite(scaleFactor)) {
        camDist_ = clampf(camDist_ / scaleFactor, 0.45f, 18.0f);
    }
}

void PaintEngine::focusCamera() {
    std::lock_guard<std::mutex> lock(mutex_);
    camTarget_ = mesh_.bounds.center();
    camDist_ = std::max(mesh_.bounds.radius() * 3.1f, 1.8f);
    camYaw_ = 0.6f;
    camPitch_ = 0.35f;
}

void PaintEngine::setCameraPreset(int preset) {
    std::lock_guard<std::mutex> lock(mutex_);
    camTarget_ = mesh_.bounds.center();
    camDist_ = std::max(mesh_.bounds.radius() * 3.1f, 1.8f);
    switch (preset) {
        case 0: // Front
            camYaw_ = 0.0f;
            camPitch_ = 0.0f;
            break;
        case 1: // Right
            camYaw_ = kPi * 0.5f;
            camPitch_ = 0.0f;
            break;
        case 2: // Top
            camYaw_ = 0.0f;
            camPitch_ = 1.45f;
            break;
        default:
            camYaw_ = 0.6f;
            camPitch_ = 0.35f;
            break;
    }
}

void PaintEngine::setBackgroundColor(float r, float g, float b) {
    std::lock_guard<std::mutex> lock(mutex_);
    bgR_ = clampf(r, 0.0f, 1.0f);
    bgG_ = clampf(g, 0.0f, 1.0f);
    bgB_ = clampf(b, 0.0f, 1.0f);
}

bool PaintEngine::screenToUvView(float sx, float sy, float& outU, float& outV, float& outSqPx) const {
    int sq = std::min(static_cast<int>(viewW_ * 0.56f), static_cast<int>(viewH_ * 0.78f));
    sq = std::max(sq, 64);
    int vx = (viewW_ - sq) / 2;
    int vy = (viewH_ - sq) / 2 - static_cast<int>(viewH_ * 0.03f);
    float gx = sx;
    float gy = static_cast<float>(viewH_) - sy;
    outU = (gx - static_cast<float>(vx)) / static_cast<float>(sq);
    outV = (gy - static_cast<float>(vy)) / static_cast<float>(sq);
    outSqPx = static_cast<float>(sq);
    return outU >= 0.0f && outU <= 1.0f && outV >= 0.0f && outV <= 1.0f;
}

bool PaintEngine::hitTestMesh(float sx, float sy) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (viewMode_ == 6) {
        float u, v, sq;
        return screenToUvView(sx, sy, u, v, sq);
    }
    HitResult hit;
    return bvh_.raycast(screenToRay(sx, sy), hit);
}

void PaintEngine::hover(float sx, float sy) {
    std::lock_guard<std::mutex> lock(mutex_);
    HitResult hit;
    if (bvh_.raycast(screenToRay(sx, sy), hit)) {
        cursorValid_ = true;
        cursorPos_ = hit.pos;
        cursorNormal_ = hit.normal;
        cursorWorldRadius_ = screenPxToWorldRadius(brushSizePx_, hit.t);
    } else {
        cursorValid_ = false;
    }
}

SampledMaterial PaintEngine::pickAtScreenLocked(float sx, float sy) {
    SampledMaterial sm;
    if (pendingCompositeDirty_.valid) {
        DirtyRect expanded = doc_.compositeDirtyRect(pendingCompositeDirty_);
        texDirtyRect_.expandRect(expanded, doc_.width(), doc_.height());
        pendingCompositeDirty_.clear();
    }
    HitResult hit;
    if (!bvh_.raycast(screenToRay(sx, sy), hit)) return sm;

    int tx = std::clamp(static_cast<int>(hit.uv.x * doc_.width()), 0, doc_.width() - 1);
    int ty = std::clamp(static_cast<int>(hit.uv.y * doc_.height()), 0, doc_.height() - 1);
    size_t off = (static_cast<size_t>(ty) * doc_.width() + tx) * 4u;

    const auto& bc = doc_.compositeBaseColor();
    const auto& mr = doc_.compositeMetalRough();
    sm.valid = true;
    sm.r = bc[off + 0u] / 255.0f;
    sm.g = bc[off + 1u] / 255.0f;
    sm.b = bc[off + 2u] / 255.0f;
    sm.roughness = mr[off + 1u] / 255.0f;
    sm.metallic = mr[off + 2u] / 255.0f;

    brushR_ = sm.r;
    brushG_ = sm.g;
    brushB_ = sm.b;
    brushRoughness_ = sm.roughness;
    brushMetallic_ = sm.metallic;
    return sm;
}

void PaintEngine::applyDabLocked(float sx, float sy, float pressure, const Mat4& invVp, DirtyRect& outDirty) {
    PaintLayer* layer = doc_.activeLayer();
    if (!layer) return;
    if (!paintColor_ && !paintRoughness_ && !paintMetallic_) return;

    HitResult hit;
    if (!bvh_.raycast(screenToRay(sx, sy, invVp), hit)) {
        cursorValid_ = false;
        return;
    }

    float p = clampf(pressure, 0.05f, 1.0f);
    float effSizePx = pressureAffectsSize_ ? (brushSizePx_ * (0.28f + 0.72f * p)) : brushSizePx_;
    float effOpacity = pressureAffectsOpacity_ ? (brushOpacity_ * (0.15f + 0.85f * p)) : brushOpacity_;
    if (effOpacity <= 0.002f) return;

    float worldRad = screenPxToWorldRadius(effSizePx, hit.t);
    cursorValid_ = true;
    cursorPos_ = hit.pos;
    cursorNormal_ = hit.normal;
    cursorWorldRadius_ = worldRad;

    const uint8_t targetR = static_cast<uint8_t>(clampf(brushR_ * 255.0f, 0.0f, 255.0f));
    const uint8_t targetG = static_cast<uint8_t>(clampf(brushG_ * 255.0f, 0.0f, 255.0f));
    const uint8_t targetB = static_cast<uint8_t>(clampf(brushB_ * 255.0f, 0.0f, 255.0f));
    const uint8_t targetRough = static_cast<uint8_t>(clampf(brushRoughness_ * 255.0f, 10.0f, 255.0f));
    const uint8_t targetMetal = static_cast<uint8_t>(clampf(brushMetallic_ * 255.0f, 0.0f, 255.0f));
    const bool erase = (tool_ == BrushTool::Eraser);

    bvh_.querySphere(hit.pos, worldRad, scratchTris_);

    const int texW = doc_.width();
    const int texH = doc_.height();
    const float innerEdge = clampf(brushHardness_, 0.0f, 0.98f);

    for (uint32_t ti : scratchTris_) {
        const Vertex& v0 = mesh_.vertices[mesh_.indices[ti * 3 + 0]];
        const Vertex& v1 = mesh_.vertices[mesh_.indices[ti * 3 + 1]];
        const Vertex& v2 = mesh_.vertices[mesh_.indices[ti * 3 + 2]];

        // Reject back-facing triangles relative to hit normal to prevent painting through thin walls
        Vec3 triN = normalize(cross(v1.pos - v0.pos, v2.pos - v0.pos));
        if (dot(triN, hit.normal) < -0.55f) continue;

        Vec2 p0{v0.uv.x * texW, v0.uv.y * texH};
        Vec2 p1{v1.uv.x * texW, v1.uv.y * texH};
        Vec2 p2{v2.uv.x * texW, v2.uv.y * texH};

        int x0 = std::clamp(static_cast<int>(std::floor(std::min({p0.x, p1.x, p2.x}))) - 1, 0, texW - 1);
        int x1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.x, p1.x, p2.x}))) + 1, 0, texW - 1);
        int y0 = std::clamp(static_cast<int>(std::floor(std::min({p0.y, p1.y, p2.y}))) - 1, 0, texH - 1);
        int y1 = std::clamp(static_cast<int>(std::ceil(std::max({p0.y, p1.y, p2.y}))) + 1, 0, texH - 1);

        // Snapshot affected 64x64 undo tiles once per triangle bbox (much faster than per-pixel)
        doc_.touchTilesInRect(x0, y0, x1, y1);

        for (int y = y0; y <= y1; ++y) {
            float py = y + 0.5f;
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f;
                float w0, w1, w2;
                bary2D(px, py, p0, p1, p2, w0, w1, w2);
                if (w0 < -0.04f || w1 < -0.04f || w2 < -0.04f) continue;

                w0 = std::max(w0, 0.0f);
                w1 = std::max(w1, 0.0f);
                w2 = std::max(w2, 0.0f);
                float sum = w0 + w1 + w2;
                if (sum > 1e-6f) { w0 /= sum; w1 /= sum; w2 /= sum; }

                Vec3 worldP = v0.pos * w0 + v1.pos * w1 + v2.pos * w2;
                float dist = length(worldP - hit.pos);
                if (dist >= worldRad) continue;

                float dNorm = dist / std::max(worldRad, 1e-5f);
                float falloff = 1.0f - smoothstepf(innerEdge, 1.0f, dNorm);
                float srcA = falloff * effOpacity;
                if (srcA <= 0.002f) continue;

                size_t idx = static_cast<size_t>(y) * texW + x;

                if (erase) {
                    float keep = 1.0f - srcA;
                    if (paintColor_) {
                        size_t co = idx * 4u;
                        layer->baseColor[co + 3u] = static_cast<uint8_t>(layer->baseColor[co + 3u] * keep);
                    }
                    if (paintRoughness_) {
                        size_t ro = idx * 2u;
                        layer->roughness[ro + 1u] = static_cast<uint8_t>(layer->roughness[ro + 1u] * keep);
                    }
                    if (paintMetallic_) {
                        size_t mo = idx * 2u;
                        layer->metallic[mo + 1u] = static_cast<uint8_t>(layer->metallic[mo + 1u] * keep);
                    }
                } else {
                    if (paintColor_) {
                        size_t co = idx * 4u;
                        float dstA = layer->baseColor[co + 3u] / 255.0f;
                        float outA = srcA + dstA * (1.0f - srcA);
                        if (outA > 1e-4f) {
                            layer->baseColor[co + 0u] = static_cast<uint8_t>(clampf((targetR * srcA + layer->baseColor[co + 0u] * dstA * (1.0f - srcA)) / outA, 0.0f, 255.0f));
                            layer->baseColor[co + 1u] = static_cast<uint8_t>(clampf((targetG * srcA + layer->baseColor[co + 1u] * dstA * (1.0f - srcA)) / outA, 0.0f, 255.0f));
                            layer->baseColor[co + 2u] = static_cast<uint8_t>(clampf((targetB * srcA + layer->baseColor[co + 2u] * dstA * (1.0f - srcA)) / outA, 0.0f, 255.0f));
                            layer->baseColor[co + 3u] = static_cast<uint8_t>(clampf(outA * 255.0f, 0.0f, 255.0f));
                        }
                    }
                    if (paintRoughness_) {
                        size_t ro = idx * 2u;
                        float dstA = layer->roughness[ro + 1u] / 255.0f;
                        float outA = srcA + dstA * (1.0f - srcA);
                        if (outA > 1e-4f) {
                            layer->roughness[ro + 0u] = static_cast<uint8_t>(clampf((targetRough * srcA + layer->roughness[ro + 0u] * dstA * (1.0f - srcA)) / outA, 0.0f, 255.0f));
                            layer->roughness[ro + 1u] = static_cast<uint8_t>(clampf(outA * 255.0f, 0.0f, 255.0f));
                        }
                    }
                    if (paintMetallic_) {
                        size_t mo = idx * 2u;
                        float dstA = layer->metallic[mo + 1u] / 255.0f;
                        float outA = srcA + dstA * (1.0f - srcA);
                        if (outA > 1e-4f) {
                            layer->metallic[mo + 0u] = static_cast<uint8_t>(clampf((targetMetal * srcA + layer->metallic[mo + 0u] * dstA * (1.0f - srcA)) / outA, 0.0f, 255.0f));
                            layer->metallic[mo + 1u] = static_cast<uint8_t>(clampf(outA * 255.0f, 0.0f, 255.0f));
                        }
                    }
                }

                outDirty.expand(x, y, texW, texH);
            }
        }
    }
}

void PaintEngine::setUseGpuEngine(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ == enabled) return;
    useGpuEngine_ = enabled;
    gpuQueue_.clear();
    if (enabled) {
        gpuNeedsSync_ = true;
    } else {
        if (doc_.width() != texSize_ || doc_.layers().empty()) {
            doc_.init(texSize_, texSize_, mesh_, nullptr);
        }
        texFullDirty_ = true;
    }
}

bool PaintEngine::isGpuEngineActive() {
    std::lock_guard<std::mutex> lock(mutex_);
    return useGpuEngine_ && gpu_.isReady();
}

void PaintEngine::setTextureResolution(int res) {
    std::lock_guard<std::mutex> lock(mutex_);
    int targetRes = (res >= 2048) ? 2048 : 1024;
    texSize_ = targetRes;
    if (useGpuEngine_ && gpu_.isReady()) {
        if (gpu_.width() == targetRes) return;
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::ResizeResolution;
        cmd.hitTx = targetRes;
        gpuQueue_.push_back(std::move(cmd));
    } else {
        if (doc_.width() == targetRes) return;
        doc_.init(targetRes, targetRes, mesh_, nullptr);
        texFullDirty_ = true;
    }
}

int PaintEngine::getTextureResolution() {
    std::lock_guard<std::mutex> lock(mutex_);
    return texSize_;
}

void PaintEngine::refreshCachedLayersLocked() {
    if (gpu_.isReady()) {
        cachedLayers_ = gpu_.getLayerSummaries();
    } else {
        cachedLayers_ = doc_.getLayerSummaries();
    }
}

float PaintEngine::nextRand01() {
    uint32_t x = rngState_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState_ = x;
    return static_cast<float>(x & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

void PaintEngine::enqueueGpuDabAtWorldLocked(
    const Vec3& hitPos,
    const Vec3& hitNormal,
    float worldRad,
    float effSizePx,
    float effOpacity,
    float strokeAngle,
    int texW
) {
    float effRad = worldRad;
    float effAngle = strokeAngle;
    if (brushJitter_ > 0.001f) {
        effRad *= (1.0f - brushJitter_ * 0.45f * nextRand01());
        effAngle += (nextRand01() - 0.5f) * 2.0f * kPi * brushJitter_;
    }

    bvh_.querySphere(hitPos, effRad, scratchTris_);
    if (scratchTris_.empty()) return;

    const int texH = texW;
    DirtyRect uvDirty;
    std::vector<uint32_t> triIndices;
    triIndices.reserve(scratchTris_.size() * 3u);
    Vec2 hitUv{0.5f, 0.5f};
    float bestDistSq = 1e30f;

    for (uint32_t ti : scratchTris_) {
        uint32_t i0 = mesh_.indices[ti * 3 + 0];
        uint32_t i1 = mesh_.indices[ti * 3 + 1];
        uint32_t i2 = mesh_.indices[ti * 3 + 2];
        const Vertex& v0 = mesh_.vertices[i0];
        const Vertex& v1 = mesh_.vertices[i1];
        const Vertex& v2 = mesh_.vertices[i2];
        Vec3 triN = normalize(cross(v1.pos - v0.pos, v2.pos - v0.pos));
        if (dot(triN, hitNormal) < -0.70f) continue;

        triIndices.push_back(i0);
        triIndices.push_back(i1);
        triIndices.push_back(i2);

        Vec3 cent = (v0.pos + v1.pos + v2.pos) * (1.0f / 3.0f);
        float ds = lengthSq(cent - hitPos);
        if (ds < bestDistSq) {
            bestDistSq = ds;
            hitUv = (v0.uv + v1.uv + v2.uv) * (1.0f / 3.0f);
        }

        float minU = std::min({v0.uv.x, v1.uv.x, v2.uv.x});
        float maxU = std::max({v0.uv.x, v1.uv.x, v2.uv.x});
        float minV = std::min({v0.uv.y, v1.uv.y, v2.uv.y});
        float maxV = std::max({v0.uv.y, v1.uv.y, v2.uv.y});
        uvDirty.expand(static_cast<int>(std::floor(minU * texW)) - 2, static_cast<int>(std::floor(minV * texH)) - 2, texW, texH);
        uvDirty.expand(static_cast<int>(std::ceil(maxU * texW)) + 2, static_cast<int>(std::ceil(maxV * texH)) + 2, texW, texH);
    }
    if (!uvDirty.valid || triIndices.empty()) return;

    GpuCmd cmd;
    if (tool_ == BrushTool::Smudge) {
        cmd.type = GpuCmd::Type::StampSmudge;
    } else if (tool_ == BrushTool::Blur) {
        cmd.type = GpuCmd::Type::StampBlur;
    } else {
        cmd.type = GpuCmd::Type::StampDab;
    }
    cmd.hitTx = std::clamp(static_cast<int>(hitUv.x * texW), 0, texW - 1);
    cmd.hitTy = std::clamp(static_cast<int>(hitUv.y * texH), 0, texH - 1);
    cmd.dab.hitPos = hitPos;
    cmd.dab.hitNormal = hitNormal;
    cmd.dab.worldRadius = effRad;
    cmd.dab.opacity = effOpacity;
    cmd.dab.hardness = brushHardness_;
    cmd.dab.blurStep = clampf(effSizePx * 0.045f * (static_cast<float>(texW) / 1024.0f), 1.5f, 10.0f);
    cmd.dab.tipKind = brushTip_;
    cmd.dab.stampAngle = effAngle;
    cmd.dab.r = brushR_;
    cmd.dab.g = brushG_;
    cmd.dab.b = brushB_;
    cmd.dab.roughness = brushRoughness_;
    cmd.dab.metallic = brushMetallic_;
    cmd.dab.heightVal = brushHeight_;
    cmd.dab.emR = brushEmR_;
    cmd.dab.emG = brushEmG_;
    cmd.dab.emB = brushEmB_;
    cmd.dab.erase = (tool_ == BrushTool::Eraser);
    cmd.dab.paintColor = paintColor_;
    cmd.dab.paintRough = paintRoughness_;
    cmd.dab.paintMetal = paintMetallic_;
    cmd.dab.paintHeight = paintHeight_;
    cmd.dab.paintEmissive = paintEmissive_;
    cmd.dab.smartMaskMode = smartMaskMode_;
    cmd.dab.smartMaskStrength = smartMaskStrength_;
    cmd.dab.dirtyRect = uvDirty;
    cmd.dab.triIndices = std::move(triIndices);
    gpuQueue_.push_back(std::move(cmd));
}

void PaintEngine::enqueueGpuDabLocked(float sx, float sy, float pressure, const Mat4& invVp, float strokeAngle) {
    if (!paintColor_ && !paintRoughness_ && !paintMetallic_ && !paintHeight_ && !paintEmissive_) return;

    // 2D UV Map view direct painting
    if (viewMode_ == 6) {
        float u = 0.0f, v = 0.0f, sqPx = 1.0f;
        if (!screenToUvView(sx, sy, u, v, sqPx)) return;
        float p = clampf(pressure, 0.05f, 1.0f);
        float effSizePx = pressureAffectsSize_ ? (brushSizePx_ * (0.28f + 0.72f * p)) : brushSizePx_;
        float effOpacity = pressureAffectsOpacity_ ? (brushOpacity_ * (0.18f + 0.82f * p)) : brushOpacity_;
        if (effOpacity <= 0.002f) return;

        const int texW = activeTexSizeLocked();
        float cx = u * static_cast<float>(texW);
        float cy = v * static_cast<float>(texW);
        float radPx = std::max(1.5f, (effSizePx * 0.5f) * (static_cast<float>(texW) / std::max(sqPx, 1.0f)));
        float effAngle = strokeAngle;
        if (brushJitter_ > 0.001f) {
            radPx *= (1.0f - brushJitter_ * 0.45f * nextRand01());
            effAngle += (nextRand01() - 0.5f) * 2.0f * kPi * brushJitter_;
        }

        DirtyRect r;
        int pad = static_cast<int>(std::ceil(radPx)) + 2;
        r.expand(static_cast<int>(std::floor(cx)) - pad, static_cast<int>(std::floor(cy)) - pad, texW, texW);
        r.expand(static_cast<int>(std::ceil(cx)) + pad, static_cast<int>(std::ceil(cy)) + pad, texW, texW);
        if (!r.valid) return;

        GpuCmd cmd;
        cmd.type = GpuCmd::Type::StampDab;
        cmd.dab.is2dUv = true;
        cmd.dab.uvCenterX = cx;
        cmd.dab.uvCenterY = cy;
        cmd.dab.uvRadiusPx = radPx;
        cmd.dab.stampAngle = effAngle;
        cmd.dab.opacity = effOpacity;
        cmd.dab.hardness = brushHardness_;
        cmd.dab.tipKind = brushTip_;
        cmd.dab.r = brushR_;
        cmd.dab.g = brushG_;
        cmd.dab.b = brushB_;
        cmd.dab.roughness = brushRoughness_;
        cmd.dab.metallic = brushMetallic_;
        cmd.dab.heightVal = brushHeight_;
        cmd.dab.emR = brushEmR_;
        cmd.dab.emG = brushEmG_;
        cmd.dab.emB = brushEmB_;
        cmd.dab.erase = (tool_ == BrushTool::Eraser);
        cmd.dab.paintColor = paintColor_;
        cmd.dab.paintRough = paintRoughness_;
        cmd.dab.paintMetal = paintMetallic_;
        cmd.dab.paintHeight = paintHeight_;
        cmd.dab.paintEmissive = paintEmissive_;
        cmd.dab.smartMaskMode = smartMaskMode_;
        cmd.dab.smartMaskStrength = smartMaskStrength_;
        cmd.dab.dirtyRect = r;
        gpuQueue_.push_back(std::move(cmd));
        return;
    }

    HitResult hit;
    if (!bvh_.raycast(screenToRay(sx, sy, invVp), hit)) {
        cursorValid_ = false;
        return;
    }

    float p = clampf(pressure, 0.05f, 1.0f);
    float effSizePx = pressureAffectsSize_ ? (brushSizePx_ * (0.28f + 0.72f * p)) : brushSizePx_;
    bool isBlendTool = (tool_ == BrushTool::Smudge || tool_ == BrushTool::Blur);
    float baseStrength = isBlendTool ? blendStrength_ : brushOpacity_;
    float effOpacity = pressureAffectsOpacity_ ? (baseStrength * (0.18f + 0.82f * p)) : baseStrength;
    if (effOpacity <= 0.002f) return;

    float worldRad = screenPxToWorldRadius(effSizePx, hit.t);
    cursorValid_ = true;
    cursorPos_ = hit.pos;
    cursorNormal_ = hit.normal;
    cursorWorldRadius_ = worldRad;

    const int texW = activeTexSizeLocked();
    enqueueGpuDabAtWorldLocked(hit.pos, hit.normal, worldRad, effSizePx, effOpacity, strokeAngle, texW);

    // Symmetry mirroring (X / Y / Z) across mesh bounds center
    if ((symX_ || symY_ || symZ_) && tool_ != BrushTool::Smudge) {
        const Vec3 c = mesh_.bounds.center();
        for (int mask = 1; mask < 8; ++mask) {
            if ((mask & 1) && !symX_) continue;
            if ((mask & 2) && !symY_) continue;
            if ((mask & 4) && !symZ_) continue;
            Vec3 mp = hit.pos;
            Vec3 mn = hit.normal;
            if (mask & 1) { mp.x = 2.0f * c.x - mp.x; mn.x = -mn.x; }
            if (mask & 2) { mp.y = 2.0f * c.y - mp.y; mn.y = -mn.y; }
            if (mask & 4) { mp.z = 2.0f * c.z - mp.z; mn.z = -mn.z; }
            enqueueGpuDabAtWorldLocked(mp, mn, worldRad, effSizePx, effOpacity, -strokeAngle, texW);
        }
    }
}

void PaintEngine::drainGpuQueueLocked(DirtyRect& outDirty) {
    if (gpuQueue_.empty()) return;
    std::vector<GpuCmd> cmds;
    cmds.swap(gpuQueue_);
    bool layersChanged = false;

    for (const auto& cmd : cmds) {
        switch (cmd.type) {
            case GpuCmd::Type::BeginStroke:
                gpu_.beginStroke();
                break;
            case GpuCmd::Type::BeginSmudge:
                gpu_.beginSmudge(cmd.hitTx, cmd.hitTy);
                break;
            case GpuCmd::Type::StampDab:
                gpu_.stampDab(renderer_.meshVbo(), renderer_.meshVao(), renderer_.indexCount(), cmd.dab);
                outDirty.expandRect(cmd.dab.dirtyRect, gpu_.width(), gpu_.height());
                break;
            case GpuCmd::Type::StampSmudge:
                gpu_.stampSmudge(renderer_.meshVbo(), renderer_.meshVao(), renderer_.indexCount(), cmd.hitTx, cmd.hitTy, cmd.dab);
                outDirty.expandRect(cmd.dab.dirtyRect, gpu_.width(), gpu_.height());
                break;
            case GpuCmd::Type::StampBlur:
                gpu_.stampBlur(renderer_.meshVbo(), renderer_.meshVao(), renderer_.indexCount(), cmd.dab);
                outDirty.expandRect(cmd.dab.dirtyRect, gpu_.width(), gpu_.height());
                break;
            case GpuCmd::Type::EndStroke:
                if (outDirty.valid) {
                    gpu_.compositeDirtyRect(outDirty, GpuPaintPipeline::DilationMode::None);
                    outDirty.clear();
                }
                gpu_.endStroke();
                break;
            case GpuCmd::Type::Fill:
                gpu_.fillActiveLayer(cmd.fill);
                break;
            case GpuCmd::Type::AddLayer:
                gpu_.addLayer(cmd.str);
                layersChanged = true;
                break;
            case GpuCmd::Type::DeleteLayer:
                gpu_.deleteLayer(cmd.layerId);
                layersChanged = true;
                break;
            case GpuCmd::Type::SetLayerVisible:
                gpu_.setLayerVisible(cmd.layerId, cmd.flag);
                layersChanged = true;
                break;
            case GpuCmd::Type::SetLayerOpacity:
                gpu_.setLayerOpacity(cmd.layerId, cmd.fval);
                layersChanged = true;
                break;
            case GpuCmd::Type::SetLayerBlendMode:
                gpu_.setLayerBlendMode(cmd.layerId, cmd.hitTx);
                layersChanged = true;
                break;
            case GpuCmd::Type::MoveLayer:
                gpu_.moveLayer(cmd.layerId, cmd.hitTx);
                layersChanged = true;
                break;
            case GpuCmd::Type::DuplicateLayer:
                gpu_.duplicateLayer(cmd.layerId);
                layersChanged = true;
                break;
            case GpuCmd::Type::MergeLayerDown:
                gpu_.mergeLayerDown(cmd.layerId);
                layersChanged = true;
                break;
            case GpuCmd::Type::SetActiveLayer:
                gpu_.setActiveLayer(cmd.layerId);
                layersChanged = true;
                break;
            case GpuCmd::Type::Undo:
                gpu_.undo();
                layersChanged = true;
                break;
            case GpuCmd::Type::Redo:
                gpu_.redo();
                layersChanged = true;
                break;
            case GpuCmd::Type::ResizeResolution:
                gpu_.resizeCanvasPreservingLayers(cmd.hitTx, cmd.hitTx, renderer_.meshVao(), renderer_.indexCount());
                outDirty.clear();
                break;
            case GpuCmd::Type::SetPartMask:
                gpu_.setPartMaskTriangles(renderer_.meshVbo(), cmd.maskIndices);
                break;
            case GpuCmd::Type::ClearPartMask:
                gpu_.clearPartMask();
                break;
            case GpuCmd::Type::UploadAoCurv:
                gpu_.uploadBakedAoCurvFromVertices(mesh_, cmd.aoCurvBuf);
                break;
        }
    }
    if (layersChanged) {
        refreshCachedLayersLocked();
    }
}

SampledMaterial PaintEngine::pickMaterialOnGl(float sx, float sy) {
    std::lock_guard<std::mutex> lock(mutex_);
    SampledMaterial sm;
    if (useGpuEngine_ && gpu_.isReady()) {
        if (gpuNeedsSync_) {
            gpu_.syncFromDocument(doc_);
            cachedLayers_ = gpu_.getLayerSummaries();
            gpuNeedsSync_ = false;
        }
        DirtyRect d;
        drainGpuQueueLocked(d);
        if (d.valid) gpu_.compositeDirtyRect(d, GpuPaintPipeline::DilationMode::FullWithMip);
        gpu_.ensureDilated();

        int tx = 0, ty = 0;
        if (viewMode_ == 6) {
            float u = 0.0f, v = 0.0f, sqPx = 1.0f;
            if (!screenToUvView(sx, sy, u, v, sqPx)) return sm;
            tx = std::clamp(static_cast<int>(u * gpu_.width()), 0, gpu_.width() - 1);
            ty = std::clamp(static_cast<int>(v * gpu_.height()), 0, gpu_.height() - 1);
        } else {
            HitResult hit;
            if (!bvh_.raycast(screenToRay(sx, sy), hit)) return sm;
            tx = std::clamp(static_cast<int>(hit.uv.x * gpu_.width()), 0, gpu_.width() - 1);
            ty = std::clamp(static_cast<int>(hit.uv.y * gpu_.height()), 0, gpu_.height() - 1);
        }
        if (gpu_.readPixel(tx, ty, sm.r, sm.g, sm.b, sm.roughness, sm.metallic)) {
            sm.valid = true;
            brushR_ = sm.r;
            brushG_ = sm.g;
            brushB_ = sm.b;
            brushRoughness_ = sm.roughness;
            brushMetallic_ = sm.metallic;
        }
        return sm;
    }
    return pickAtScreenLocked(sx, sy);
}

SampledMaterial PaintEngine::strokeDown(float sx, float sy, float pressure) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (tool_ == BrushTool::Eyedropper) {
        if (useGpuEngine_ && gpu_.isReady()) return {};
        return pickAtScreenLocked(sx, sy);
    }
    if (tool_ == BrushTool::Fill) {
        bool canFill = false;
        if (viewMode_ == 6) {
            float u, v, sq;
            canFill = screenToUvView(sx, sy, u, v, sq);
        } else {
            HitResult hit;
            canFill = bvh_.raycast(screenToRay(sx, sy), hit);
        }
        if (canFill) {
            if (useGpuEngine_ && gpu_.isReady()) {
                GpuCmd cmd;
                cmd.type = GpuCmd::Type::Fill;
                cmd.fill = {brushR_, brushG_, brushB_, brushRoughness_, brushMetallic_,
                            brushHeight_, brushEmR_, brushEmG_, brushEmB_, brushOpacity_,
                            paintColor_, paintRoughness_, paintMetallic_, paintHeight_, paintEmissive_,
                            smartMaskMode_, smartMaskStrength_};
                gpuQueue_.push_back(std::move(cmd));
            } else {
                uint8_t r = static_cast<uint8_t>(clampf(brushR_ * 255.0f, 0.0f, 255.0f));
                uint8_t g = static_cast<uint8_t>(clampf(brushG_ * 255.0f, 0.0f, 255.0f));
                uint8_t b = static_cast<uint8_t>(clampf(brushB_ * 255.0f, 0.0f, 255.0f));
                uint8_t ro = static_cast<uint8_t>(clampf(brushRoughness_ * 255.0f, 10.0f, 255.0f));
                uint8_t me = static_cast<uint8_t>(clampf(brushMetallic_ * 255.0f, 0.0f, 255.0f));
                doc_.fillActiveLayer(r, g, b, ro, me, brushOpacity_, paintColor_, paintRoughness_, paintMetallic_);
                texFullDirty_ = true;
            }
        }
        return {};
    }

    strokeActive_ = true;
    lastSx_ = sx;
    lastSy_ = sy;
    lastPressure_ = pressure;

    const Mat4 invVp = (getProjMat() * getViewMat()).inverted();
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd beginCmd;
        beginCmd.type = GpuCmd::Type::BeginStroke;
        gpuQueue_.push_back(std::move(beginCmd));
        if (tool_ == BrushTool::Smudge) {
            HitResult hit;
            if (bvh_.raycast(screenToRay(sx, sy, invVp), hit)) {
                GpuCmd smCmd;
                smCmd.type = GpuCmd::Type::BeginSmudge;
                int ts = activeTexSizeLocked();
                smCmd.hitTx = std::clamp(static_cast<int>(hit.uv.x * ts), 0, ts - 1);
                smCmd.hitTy = std::clamp(static_cast<int>(hit.uv.y * ts), 0, ts - 1);
                gpuQueue_.push_back(std::move(smCmd));
            }
        }
        enqueueGpuDabLocked(sx, sy, pressure, invVp, 0.0f);
        return {};
    }

    doc_.beginStroke();
    DirtyRect localDirty;
    applyDabLocked(sx, sy, pressure, invVp, localDirty);
    if (localDirty.valid) {
        pendingCompositeDirty_.expandRect(localDirty, doc_.width(), doc_.height());
    }
    return {};
}

SampledMaterial PaintEngine::strokeMove(float sx, float sy, float pressure) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (tool_ == BrushTool::Eyedropper) {
        if (useGpuEngine_ && gpu_.isReady()) return {};
        return pickAtScreenLocked(sx, sy);
    }
    if (!strokeActive_ || (tool_ != BrushTool::Brush && tool_ != BrushTool::Eraser &&
                           tool_ != BrushTool::Smudge && tool_ != BrushTool::Blur)) {
        return {};
    }

    float dx = sx - lastSx_;
    float dy = sy - lastSy_;
    float dist = std::hypot(dx, dy);

    const Mat4 invVp = (getProjMat() * getViewMat()).inverted();
    if (useGpuEngine_ && gpu_.isReady()) {
        float p = clampf(pressure, 0.05f, 1.0f);
        float effSizePx = pressureAffectsSize_ ? (brushSizePx_ * (0.28f + 0.72f * p)) : brushSizePx_;
        // Smart spacing: ~14-15% of brush diameter for smooth, fast GPU stamps
        float ratio = (tool_ == BrushTool::Smudge || tool_ == BrushTool::Blur) ? 0.14f : brushSpacing_;
        float step = std::max(3.0f, effSizePx * ratio);
        if (dist < step * 0.6f) return {};
        float strokeAngle = std::atan2(dy, dx);
        int steps = std::clamp(static_cast<int>(std::ceil(dist / step)), 1, 16);
        for (int i = 1; i <= steps; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(steps);
            enqueueGpuDabLocked(lastSx_ + dx * t, lastSy_ + dy * t, lastPressure_ + (pressure - lastPressure_) * t, invVp, strokeAngle);
        }
        lastSx_ = sx;
        lastSy_ = sy;
        lastPressure_ = pressure;
        return {};
    }

    float step = std::max(4.0f, brushSizePx_ * 0.28f);
    int steps = std::max(1, static_cast<int>(std::ceil(dist / step)));
    steps = std::min(steps, 12);

    DirtyRect localDirty;
    for (int i = 1; i <= steps; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(steps);
        float ix = lastSx_ + dx * t;
        float iy = lastSy_ + dy * t;
        float ip = lastPressure_ + (pressure - lastPressure_) * t;
        applyDabLocked(ix, iy, ip, invVp, localDirty);
    }

    lastSx_ = sx;
    lastSy_ = sy;
    lastPressure_ = pressure;

    if (localDirty.valid) {
        pendingCompositeDirty_.expandRect(localDirty, doc_.width(), doc_.height());
    }
    return {};
}

void PaintEngine::strokeUp() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (strokeActive_) {
        if (useGpuEngine_ && gpu_.isReady()) {
            GpuCmd endCmd;
            endCmd.type = GpuCmd::Type::EndStroke;
            gpuQueue_.push_back(std::move(endCmd));
        } else {
            doc_.endStroke();
        }
        strokeActive_ = false;
    }
}

void PaintEngine::fillActiveLayer() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::Fill;
        cmd.fill = {brushR_, brushG_, brushB_, brushRoughness_, brushMetallic_,
                    brushHeight_, brushEmR_, brushEmG_, brushEmB_, brushOpacity_,
                    paintColor_, paintRoughness_, paintMetallic_, paintHeight_, paintEmissive_,
                    smartMaskMode_, smartMaskStrength_};
        gpuQueue_.push_back(std::move(cmd));
        return;
    }
    uint8_t r = static_cast<uint8_t>(clampf(brushR_ * 255.0f, 0.0f, 255.0f));
    uint8_t g = static_cast<uint8_t>(clampf(brushG_ * 255.0f, 0.0f, 255.0f));
    uint8_t b = static_cast<uint8_t>(clampf(brushB_ * 255.0f, 0.0f, 255.0f));
    uint8_t ro = static_cast<uint8_t>(clampf(brushRoughness_ * 255.0f, 10.0f, 255.0f));
    uint8_t me = static_cast<uint8_t>(clampf(brushMetallic_ * 255.0f, 0.0f, 255.0f));
    doc_.fillActiveLayer(r, g, b, ro, me, brushOpacity_, paintColor_, paintRoughness_, paintMetallic_);
    texFullDirty_ = true;
}

bool PaintEngine::undo() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::Undo;
        gpuQueue_.push_back(std::move(cmd));
        return true;
    }
    DirtyRect d;
    if (doc_.undo(d)) {
        if (d.valid) texDirtyRect_.expandRect(d, doc_.width(), doc_.height());
        return true;
    }
    return false;
}

bool PaintEngine::redo() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::Redo;
        gpuQueue_.push_back(std::move(cmd));
        return true;
    }
    DirtyRect d;
    if (doc_.redo(d)) {
        if (d.valid) texDirtyRect_.expandRect(d, doc_.width(), doc_.height());
        return true;
    }
    return false;
}

bool PaintEngine::canUndo() {
    std::lock_guard<std::mutex> lock(mutex_);
    return (useGpuEngine_ && gpu_.isReady()) ? gpu_.canUndo() : doc_.canUndo();
}

bool PaintEngine::canRedo() {
    std::lock_guard<std::mutex> lock(mutex_);
    return (useGpuEngine_ && gpu_.isReady()) ? gpu_.canRedo() : doc_.canRedo();
}

void PaintEngine::setTool(int toolId) {
    std::lock_guard<std::mutex> lock(mutex_);
    tool_ = static_cast<BrushTool>(std::clamp(toolId, 0, 5));
}

void PaintEngine::setBrushSize(float px) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushSizePx_ = clampf(px, 4.0f, 600.0f);
}

void PaintEngine::setBrushOpacity(float op) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushOpacity_ = clampf(op, 0.01f, 1.0f);
}

void PaintEngine::setBlendStrength(float s) {
    std::lock_guard<std::mutex> lock(mutex_);
    blendStrength_ = clampf(s, 0.05f, 1.0f);
}

void PaintEngine::setBrushHardness(float h) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushHardness_ = clampf(h, 0.0f, 1.0f);
}

void PaintEngine::setBrushColor(float r, float g, float b) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushR_ = clampf(r, 0.0f, 1.0f);
    brushG_ = clampf(g, 0.0f, 1.0f);
    brushB_ = clampf(b, 0.0f, 1.0f);
}

void PaintEngine::setBrushRoughness(float r) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushRoughness_ = clampf(r, 0.04f, 1.0f);
}

void PaintEngine::setBrushMetallic(float m) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushMetallic_ = clampf(m, 0.0f, 1.0f);
}

void PaintEngine::setBrushHeight(float h) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushHeight_ = clampf(h, 0.0f, 1.0f);
}

void PaintEngine::setBrushEmissiveColor(float r, float g, float b) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushEmR_ = clampf(r, 0.0f, 1.0f);
    brushEmG_ = clampf(g, 0.0f, 1.0f);
    brushEmB_ = clampf(b, 0.0f, 1.0f);
}

void PaintEngine::setChannelMask(bool paintColor, bool paintRough, bool paintMetal) {
    std::lock_guard<std::mutex> lock(mutex_);
    paintColor_ = paintColor;
    paintRoughness_ = paintRough;
    paintMetallic_ = paintMetal;
}

void PaintEngine::setChannelMask5(bool paintColor, bool paintRough, bool paintMetal, bool paintHeight, bool paintEmissive) {
    std::lock_guard<std::mutex> lock(mutex_);
    paintColor_ = paintColor;
    paintRoughness_ = paintRough;
    paintMetallic_ = paintMetal;
    paintHeight_ = paintHeight;
    paintEmissive_ = paintEmissive;
}

void PaintEngine::setPressureSettings(bool affectsSize, bool affectsOpacity) {
    std::lock_guard<std::mutex> lock(mutex_);
    pressureAffectsSize_ = affectsSize;
    pressureAffectsOpacity_ = affectsOpacity;
}

void PaintEngine::setSymmetry(bool x, bool y, bool z) {
    std::lock_guard<std::mutex> lock(mutex_);
    symX_ = x;
    symY_ = y;
    symZ_ = z;
}

void PaintEngine::setBrushTip(int tipKind) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushTip_ = std::clamp(tipKind, 0, 5);
}

void PaintEngine::setBrushSpacing(float spacing) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushSpacing_ = clampf(spacing, 0.05f, 1.0f);
}

void PaintEngine::setBrushJitter(float jitter) {
    std::lock_guard<std::mutex> lock(mutex_);
    brushJitter_ = clampf(jitter, 0.0f, 1.0f);
}

void PaintEngine::setEnvRotationDeg(float deg) {
    std::lock_guard<std::mutex> lock(mutex_);
    envRotationDeg_ = deg;
}

void PaintEngine::setExposure(float exp) {
    std::lock_guard<std::mutex> lock(mutex_);
    exposure_ = clampf(exp, 0.25f, 2.5f);
}

void PaintEngine::setViewMode(int mode) {
    std::lock_guard<std::mutex> lock(mutex_);
    viewMode_ = std::clamp(mode, 0, 6);
}

void PaintEngine::setEnvPreset(int preset) {
    std::lock_guard<std::mutex> lock(mutex_);
    envPreset_ = std::clamp(preset, 0, 3);
}

void PaintEngine::buildPartIslandsLocked() {
    const size_t triCount = mesh_.triangleCount();
    triPartId_.assign(triCount, 0u);
    if (triCount == 0) return;

    std::vector<uint32_t> parent(triCount);
    for (size_t i = 0; i < triCount; ++i) parent[i] = static_cast<uint32_t>(i);
    auto find = [&](uint32_t x) {
        while (parent[x] != x) {
            parent[x] = parent[parent[x]];
            x = parent[x];
        }
        return x;
    };
    auto unite = [&](uint32_t a, uint32_t b) {
        uint32_t ra = find(a), rb = find(b);
        if (ra != rb) parent[rb] = ra;
    };

    auto quantKey = [](const Vertex& v) -> uint64_t {
        int64_t qx = static_cast<int64_t>(std::llround(v.pos.x * 2000.0f));
        int64_t qy = static_cast<int64_t>(std::llround(v.pos.y * 2000.0f));
        int64_t qz = static_cast<int64_t>(std::llround(v.pos.z * 2000.0f));
        int64_t qu = static_cast<int64_t>(std::llround(v.uv.x * 500.0f));
        int64_t qv = static_cast<int64_t>(std::llround(v.uv.y * 500.0f));
        uint64_t h = static_cast<uint64_t>(qx) * 73856093ull ^
                     static_cast<uint64_t>(qy) * 19349663ull ^
                     static_cast<uint64_t>(qz) * 83492791ull ^
                     static_cast<uint64_t>(qu) * 2654435761ull ^
                     static_cast<uint64_t>(qv) * 97531ull;
        return h;
    };

    std::unordered_map<uint64_t, uint32_t> firstOwner;
    firstOwner.reserve(mesh_.vertices.size());
    for (size_t ti = 0; ti < triCount; ++ti) {
        for (int k = 0; k < 3; ++k) {
            uint64_t h = quantKey(mesh_.vertices[mesh_.indices[ti * 3 + k]]);
            auto it = firstOwner.find(h);
            if (it == firstOwner.end()) {
                firstOwner.emplace(h, static_cast<uint32_t>(ti));
            } else {
                unite(static_cast<uint32_t>(ti), it->second);
            }
        }
    }
    for (size_t ti = 0; ti < triCount; ++ti) {
        triPartId_[ti] = find(static_cast<uint32_t>(ti));
    }
}

bool PaintEngine::selectPartMaskAtScreen(float sx, float sy) {
    std::lock_guard<std::mutex> lock(mutex_);
    HitResult hit;
    if (!bvh_.raycast(screenToRay(sx, sy), hit)) return false;
    if (hit.triIndex >= triPartId_.size()) return false;
    uint32_t pid = triPartId_[hit.triIndex];

    GpuCmd cmd;
    cmd.type = GpuCmd::Type::SetPartMask;
    cmd.maskIndices.reserve(mesh_.indices.size() / 2u);
    for (size_t ti = 0; ti < triPartId_.size(); ++ti) {
        if (triPartId_[ti] == pid) {
            cmd.maskIndices.push_back(mesh_.indices[ti * 3 + 0]);
            cmd.maskIndices.push_back(mesh_.indices[ti * 3 + 1]);
            cmd.maskIndices.push_back(mesh_.indices[ti * 3 + 2]);
        }
    }
    if (cmd.maskIndices.empty()) return false;
    gpuQueue_.push_back(std::move(cmd));
    partMaskActiveMeta_ = true;
    return true;
}

void PaintEngine::clearPartMask() {
    std::lock_guard<std::mutex> lock(mutex_);
    GpuCmd cmd;
    cmd.type = GpuCmd::Type::ClearPartMask;
    gpuQueue_.push_back(std::move(cmd));
    partMaskActiveMeta_ = false;
}

bool PaintEngine::isPartMaskActive() {
    std::lock_guard<std::mutex> lock(mutex_);
    return partMaskActiveMeta_;
}

void PaintEngine::computeAndQueueAoCurvatureLocked() {
    const size_t vCount = mesh_.vertices.size();
    const size_t triCount = mesh_.triangleCount();
    if (vCount == 0 || triCount == 0) return;

    // Weld vertices by 3D position so hard-edge / UV-split meshes share true adjacency
    auto quantPosKey = [](const Vec3& p) -> uint64_t {
        uint64_t qx = static_cast<uint64_t>(static_cast<int64_t>(std::llround(p.x * 2000.0f)));
        uint64_t qy = static_cast<uint64_t>(static_cast<int64_t>(std::llround(p.y * 2000.0f)));
        uint64_t qz = static_cast<uint64_t>(static_cast<int64_t>(std::llround(p.z * 2000.0f)));
        return (qx * 73856093ull) ^ (qy * 19349663ull) ^ (qz * 83492791ull);
    };

    std::unordered_map<uint64_t, uint32_t> posToWeld;
    posToWeld.reserve(vCount);
    std::vector<uint32_t> vertToWeld(vCount);
    std::vector<Vec3> weldPos;
    weldPos.reserve(vCount);
    for (size_t i = 0; i < vCount; ++i) {
        uint64_t key = quantPosKey(mesh_.vertices[i].pos);
        auto it = posToWeld.find(key);
        if (it == posToWeld.end()) {
            uint32_t wid = static_cast<uint32_t>(weldPos.size());
            posToWeld.emplace(key, wid);
            weldPos.push_back(mesh_.vertices[i].pos);
            vertToWeld[i] = wid;
        } else {
            vertToWeld[i] = it->second;
        }
    }

    const size_t wCount = weldPos.size();
    std::vector<Vec3> weldSmoothN(wCount, {0.0f, 0.0f, 0.0f});
    std::vector<Vec3> weldNeighborSum(wCount, {0.0f, 0.0f, 0.0f});
    std::vector<float> weldEdgeLenSum(wCount, 0.0f);
    std::vector<float> weldNeighborCnt(wCount, 0.0f);

    for (size_t ti = 0; ti < triCount; ++ti) {
        uint32_t i0 = mesh_.indices[ti * 3 + 0];
        uint32_t i1 = mesh_.indices[ti * 3 + 1];
        uint32_t i2 = mesh_.indices[ti * 3 + 2];
        uint32_t w0 = vertToWeld[i0];
        uint32_t w1 = vertToWeld[i1];
        uint32_t w2 = vertToWeld[i2];
        const Vec3& p0 = mesh_.vertices[i0].pos;
        const Vec3& p1 = mesh_.vertices[i1].pos;
        const Vec3& p2 = mesh_.vertices[i2].pos;
        Vec3 faceN = cross(p1 - p0, p2 - p0); // area-weighted
        weldSmoothN[w0] += faceN;
        weldSmoothN[w1] += faceN;
        weldSmoothN[w2] += faceN;

        auto addEdge = [&](uint32_t a, uint32_t b, const Vec3& pa, const Vec3& pb) {
            if (a == b) return;
            float elen = length(pb - pa);
            if (elen < 1e-6f) return;
            weldNeighborSum[a] += pb; weldEdgeLenSum[a] += elen; weldNeighborCnt[a] += 1.0f;
            weldNeighborSum[b] += pa; weldEdgeLenSum[b] += elen; weldNeighborCnt[b] += 1.0f;
        };
        addEdge(w0, w1, p0, p1);
        addEdge(w1, w2, p1, p2);
        addEdge(w2, w0, p2, p0);
    }

    // Precompute welded AO + signed curvature once per unique 3D position
    static const Vec3 kDirs[10] = {
        {0.0f, 1.0f, 0.0f},
        {0.65f, 0.76f, 0.0f}, {-0.65f, 0.76f, 0.0f}, {0.0f, 0.76f, 0.65f}, {0.0f, 0.76f, -0.65f},
        {0.58f, 0.50f, 0.64f}, {-0.58f, 0.50f, 0.64f}, {0.58f, 0.50f, -0.64f}, {-0.58f, 0.50f, -0.64f},
        {0.85f, 0.52f, 0.0f}
    };
    const float maxDist = std::max(mesh_.bounds.radius() * 0.65f, 0.35f);
    const float bias = maxDist * 0.015f;

    std::vector<float> weldAo(wCount, 1.0f);
    std::vector<float> weldConvex(wCount, 0.0f);
    std::vector<float> weldConcave(wCount, 0.0f);
    std::vector<Vec3> weldUnitSmoothN(wCount, {0.0f, 1.0f, 0.0f});

    for (size_t w = 0; w < wCount; ++w) {
        Vec3 sn = normalize(weldSmoothN[w]);
        weldUnitSmoothN[w] = sn;

        if (weldNeighborCnt[w] > 0.0f) {
            Vec3 avgPos = weldNeighborSum[w] * (1.0f / weldNeighborCnt[w]);
            Vec3 lap = avgPos - weldPos[w];
            float avgLen = std::max(weldEdgeLenSum[w] / weldNeighborCnt[w], 1e-4f);
            float signedCurv = dot(lap, sn) / avgLen;
            weldConvex[w] = clampf(-signedCurv * 3.5f, 0.0f, 1.0f);
            weldConcave[w] = clampf(signedCurv * 4.0f, 0.0f, 1.0f);
        }

        Vec3 ref = (std::fabs(sn.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        Vec3 t = normalize(cross(ref, sn));
        Vec3 b = normalize(cross(sn, t));

        float occ = 0.0f;
        Vec3 orig = weldPos[w] + sn * bias;
        for (int k = 0; k < 10; ++k) {
            const Vec3& ld = kDirs[k];
            Vec3 wd = normalize(t * ld.x + sn * ld.y + b * ld.z);
            HitResult h;
            if (bvh_.raycast({orig, wd}, h) && h.t < maxDist) {
                occ += (1.0f - h.t / maxDist);
            }
        }
        weldAo[w] = clampf(1.0f - (occ / 10.0f) * 1.35f, 0.0f, 1.0f);
    }

    std::vector<float> aoCurv(vCount * 2u);
    for (size_t i = 0; i < vCount; ++i) {
        uint32_t w = vertToWeld[i];
        Vec3 n = normalize(mesh_.vertices[i].normal);
        float hardEdge = clampf((1.0f - dot(n, weldUnitSmoothN[w])) * 2.0f, 0.0f, 1.0f);
        float convex = clampf(weldConvex[w] + hardEdge * (1.0f - weldConcave[w]), 0.0f, 1.0f);
        float aoOut = clampf(weldAo[w] * (1.0f - weldConcave[w] * 0.85f), 0.0f, 1.0f);
        aoCurv[i * 2u + 0u] = aoOut;
        aoCurv[i * 2u + 1u] = convex;
    }

    GpuCmd cmd;
    cmd.type = GpuCmd::Type::UploadAoCurv;
    cmd.aoCurvBuf = std::move(aoCurv);
    gpuQueue_.push_back(std::move(cmd));
    aoCurvBaked_ = true;
}

void PaintEngine::bakeAoCurvature() {
    std::lock_guard<std::mutex> lock(mutex_);
    computeAndQueueAoCurvatureLocked();
}

void PaintEngine::setSmartMask(int mode, float strength) {
    std::lock_guard<std::mutex> lock(mutex_);
    smartMaskMode_ = std::clamp(mode, 0, 2);
    smartMaskStrength_ = clampf(strength, 0.0f, 1.0f);
    if (smartMaskMode_ != 0 && !aoCurvBaked_) {
        computeAndQueueAoCurvatureLocked();
    }
}

std::vector<LayerSummary> PaintEngine::getLayers() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        return cachedLayers_;
    }
    return doc_.getLayerSummaries();
}

bool PaintEngine::addLayer(const std::string& name) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        if (static_cast<int>(cachedLayers_.size()) >= GpuPaintPipeline::kMaxLayers) return false;
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::AddLayer;
        cmd.str = name;
        gpuQueue_.push_back(std::move(cmd));
        uint32_t newId = metaNextLayerId_++;
        for (auto& l : cachedLayers_) l.active = false;
        LayerSummary s;
        s.id = newId;
        s.name = name.empty() ? ("Layer " + std::to_string(newId - 1)) : name;
        s.visible = true;
        s.opacity = 1.0f;
        s.active = true;
        cachedLayers_.insert(cachedLayers_.begin(), std::move(s));
        return true;
    }
    return doc_.addLayer(name);
}

bool PaintEngine::deleteLayer(uint32_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        if (cachedLayers_.size() <= 1) return false;
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::DeleteLayer;
        cmd.layerId = id;
        gpuQueue_.push_back(std::move(cmd));
        cachedLayers_.erase(
            std::remove_if(cachedLayers_.begin(), cachedLayers_.end(), [id](const LayerSummary& l) { return l.id == id; }),
            cachedLayers_.end()
        );
        if (!cachedLayers_.empty()) {
            bool anyActive = false;
            for (const auto& l : cachedLayers_) if (l.active) anyActive = true;
            if (!anyActive) cachedLayers_.front().active = true;
        }
        return true;
    }
    if (doc_.deleteLayer(id)) {
        texFullDirty_ = true;
        return true;
    }
    return false;
}

bool PaintEngine::setLayerVisible(uint32_t id, bool visible) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::SetLayerVisible;
        cmd.layerId = id;
        cmd.flag = visible;
        gpuQueue_.push_back(std::move(cmd));
        for (auto& l : cachedLayers_) if (l.id == id) l.visible = visible;
        return true;
    }
    if (doc_.setLayerVisible(id, visible)) {
        texFullDirty_ = true;
        return true;
    }
    return false;
}

bool PaintEngine::setLayerOpacity(uint32_t id, float opacity) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::SetLayerOpacity;
        cmd.layerId = id;
        cmd.fval = clampf(opacity, 0.0f, 1.0f);
        gpuQueue_.push_back(std::move(cmd));
        for (auto& l : cachedLayers_) if (l.id == id) l.opacity = clampf(opacity, 0.0f, 1.0f);
        return true;
    }
    if (doc_.setLayerOpacity(id, opacity)) {
        texFullDirty_ = true;
        return true;
    }
    return false;
}

bool PaintEngine::setActiveLayer(uint32_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::SetActiveLayer;
        cmd.layerId = id;
        gpuQueue_.push_back(std::move(cmd));
        for (auto& l : cachedLayers_) l.active = (l.id == id);
        return true;
    }
    return doc_.setActiveLayer(id);
}

bool PaintEngine::setLayerBlendMode(uint32_t id, int mode) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        int m = std::clamp(mode, 0, 4);
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::SetLayerBlendMode;
        cmd.layerId = id;
        cmd.hitTx = m;
        gpuQueue_.push_back(std::move(cmd));
        for (auto& l : cachedLayers_) if (l.id == id) l.blendMode = m;
        return true;
    }
    return false;
}

bool PaintEngine::moveLayer(uint32_t id, int delta) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::MoveLayer;
        cmd.layerId = id;
        cmd.hitTx = delta;
        gpuQueue_.push_back(std::move(cmd));
        // cachedLayers_ is top-to-bottom (reversed from GPU bottom-to-top)
        int cIdx = -1;
        for (size_t i = 0; i < cachedLayers_.size(); ++i) {
            if (cachedLayers_[i].id == id) { cIdx = static_cast<int>(i); break; }
        }
        if (cIdx >= 0) {
            int cTarget = std::clamp(cIdx - delta, 0, static_cast<int>(cachedLayers_.size()) - 1);
            if (cTarget != cIdx) std::swap(cachedLayers_[cIdx], cachedLayers_[cTarget]);
        }
        return true;
    }
    return false;
}

bool PaintEngine::duplicateLayer(uint32_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        if (static_cast<int>(cachedLayers_.size()) >= GpuPaintPipeline::kMaxLayers) return false;
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::DuplicateLayer;
        cmd.layerId = id;
        gpuQueue_.push_back(std::move(cmd));
        return true;
    }
    return false;
}

bool PaintEngine::mergeLayerDown(uint32_t id) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        if (cachedLayers_.size() <= 1) return false;
        GpuCmd cmd;
        cmd.type = GpuCmd::Type::MergeLayerDown;
        cmd.layerId = id;
        gpuQueue_.push_back(std::move(cmd));
        return true;
    }
    return false;
}

std::vector<uint8_t> PaintEngine::exportGlbBytes() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        if (gpuNeedsSync_) {
            gpu_.syncFromDocument(doc_, false);
            gpu_.buildGpuUvMask(renderer_.meshVao(), renderer_.indexCount());
            cachedLayers_ = gpu_.getLayerSummaries();
            gpuNeedsSync_ = false;
        }
        DirtyRect d;
        drainGpuQueueLocked(d);
        if (d.valid) gpu_.compositeDirtyRect(d, GpuPaintPipeline::DilationMode::FullWithMip);
        gpu_.ensureDilated();

        std::vector<uint8_t> bc, mr, norm, em;
        if (gpu_.readCompositeBuffers(bc, mr)) {
            bool hasN = gpu_.readNormalBuffer(norm);
            bool hasE = gpu_.readEmissiveBuffer(em);
            const size_t pxCount = static_cast<size_t>(gpu_.width()) * static_cast<size_t>(gpu_.height());
            size_t bcNonZero = 0, mrNonZero = 0, normNonFlat = 0, emNonZero = 0;
            for (size_t i = 0; i < pxCount; ++i) {
                const size_t o = i * 4u;
                if (bc[o] | bc[o + 1] | bc[o + 2] | bc[o + 3]) ++bcNonZero;
                if (mr[o] | mr[o + 1] | mr[o + 2] | mr[o + 3]) ++mrNonZero;
            }
            if (hasN && norm.size() >= pxCount * 4u) {
                for (size_t i = 0; i < pxCount; ++i) {
                    const size_t o = i * 4u;
                    if (std::abs(static_cast<int>(norm[o]) - 128) > 2 ||
                        std::abs(static_cast<int>(norm[o + 1]) - 128) > 2) {
                        ++normNonFlat;
                    }
                }
            }
            if (hasE && em.size() >= pxCount * 4u) {
                for (size_t i = 0; i < pxCount; ++i) {
                    const size_t o = i * 4u;
                    if (em[o] | em[o + 1] | em[o + 2]) ++emNonZero;
                }
            }
            __android_log_print(
                ANDROID_LOG_INFO, "KorbeloPaint",
                "exportGlb %dx%d bcNonZero=%zu mrNonZero=%zu hasN=%d normNonFlat=%zu hasE=%d emNonZero=%zu",
                gpu_.width(), gpu_.height(), bcNonZero, mrNonZero,
                hasN ? 1 : 0, normNonFlat, hasE ? 1 : 0, emNonZero
            );
            return exportGlb(mesh_, bc, mr, gpu_.width(), gpu_.height(), hasN ? &norm : nullptr, hasE ? &em : nullptr);
        }
    }
    if (pendingCompositeDirty_.valid) {
        doc_.compositeDirtyRect(pendingCompositeDirty_);
        pendingCompositeDirty_.clear();
    }
    return exportGlb(mesh_, doc_.compositeBaseColor(), doc_.compositeMetalRough(), doc_.width(), doc_.height());
}

std::vector<uint8_t> PaintEngine::exportPngBytes(int channelKind) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (useGpuEngine_ && gpu_.isReady()) {
        if (gpuNeedsSync_) {
            gpu_.syncFromDocument(doc_, false);
            gpu_.buildGpuUvMask(renderer_.meshVao(), renderer_.indexCount());
            cachedLayers_ = gpu_.getLayerSummaries();
            gpuNeedsSync_ = false;
        }
        DirtyRect d;
        drainGpuQueueLocked(d);
        if (d.valid) gpu_.compositeDirtyRect(d, GpuPaintPipeline::DilationMode::FullWithMip);
        gpu_.ensureDilated();

        std::vector<uint8_t> bc, mr, norm, em;
        if (channelKind == 4) {
            gpu_.readNormalBuffer(norm);
            return exportChannelPng(bc, mr, gpu_.width(), gpu_.height(), channelKind, &norm, nullptr);
        }
        if (channelKind == 5) {
            gpu_.readEmissiveBuffer(em);
            return exportChannelPng(bc, mr, gpu_.width(), gpu_.height(), channelKind, nullptr, &em);
        }
        if (gpu_.readCompositeBuffers(bc, mr)) {
            return exportChannelPng(bc, mr, gpu_.width(), gpu_.height(), channelKind);
        }
    }
    if (pendingCompositeDirty_.valid) {
        doc_.compositeDirtyRect(pendingCompositeDirty_);
        pendingCompositeDirty_.clear();
    }
    return exportChannelPng(doc_.compositeBaseColor(), doc_.compositeMetalRough(), doc_.width(), doc_.height(), channelKind);
}

namespace {

bool writeBinaryFile(const std::string& path, const uint8_t* data, size_t size) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    if (size > 0 && data) {
        ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    return ofs.good();
}

std::string escapeJsonStr(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out.push_back(static_cast<char>(c));
    }
    return out;
}

} // namespace

bool PaintEngine::captureAutosaveOnGl() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!glReady_) return false;

    AutosaveBuffer snap;
    snap.activeTool = static_cast<int>(tool_);
    snap.paintColor = paintColor_;
    snap.paintRough = paintRoughness_;
    snap.paintMetal = paintMetallic_;

    if (useGpuEngine_ && gpu_.isReady()) {
        if (gpuNeedsSync_) {
            gpu_.syncFromDocument(doc_, false);
            gpu_.buildGpuUvMask(renderer_.meshVao(), renderer_.indexCount());
            cachedLayers_ = gpu_.getLayerSummaries();
            gpuNeedsSync_ = false;
        }
        DirtyRect d;
        drainGpuQueueLocked(d);
        if (d.valid) gpu_.compositeDirtyRect(d, GpuPaintPipeline::DilationMode::FullWithMip);

        int w = 0, h = 0;
        if (!gpu_.readAllLayers(snap.layers, w, h, snap.activeLayerId)) return false;
        snap.texRes = w;
    } else {
        snap.texRes = doc_.width();
        snap.activeLayerId = doc_.activeLayerId();
        const size_t pxCount = static_cast<size_t>(doc_.width()) * static_cast<size_t>(doc_.height());
        for (const auto& sl : doc_.layers()) {
            GpuPaintPipeline::GpuLayerDump gd;
            gd.id = sl.id;
            gd.name = sl.name;
            gd.visible = sl.visible;
            gd.opacity = sl.opacity;
            gd.colorRgba = sl.baseColor;
            gd.matRgba.resize(pxCount * 4u);
            for (size_t i = 0; i < pxCount; ++i) {
                gd.matRgba[i * 4u + 0u] = sl.roughness[i * 2u + 0u];
                gd.matRgba[i * 4u + 1u] = sl.roughness[i * 2u + 1u];
                gd.matRgba[i * 4u + 2u] = sl.metallic[i * 2u + 0u];
                gd.matRgba[i * 4u + 3u] = sl.metallic[i * 2u + 1u];
            }
            snap.layers.push_back(std::move(gd));
        }
    }

    if (autosaveModelDirty_) {
        snap.meshGlbBytes = exportMeshOnlyGlb(mesh_);
        autosaveModelDirty_ = false;
    }
    snap.valid = true;

    std::lock_guard<std::mutex> aLock(autosaveMutex_);
    autosaveBuf_ = std::move(snap);
    return true;
}

bool PaintEngine::writeAutosaveToDisk(const std::string& dirPath) {
    AutosaveBuffer snap;
    {
        std::lock_guard<std::mutex> aLock(autosaveMutex_);
        if (!autosaveBuf_.valid) return false;
        snap = std::move(autosaveBuf_);
        autosaveBuf_.valid = false;
    }

    if (!snap.meshGlbBytes.empty()) {
        std::string tmpModel = dirPath + "/model.glb.tmp";
        std::string dstModel = dirPath + "/model.glb";
        if (writeBinaryFile(tmpModel, snap.meshGlbBytes.data(), snap.meshGlbBytes.size())) {
            std::rename(tmpModel.c_str(), dstModel.c_str());
        }
    }

    const size_t pxCount = static_cast<size_t>(snap.texRes) * static_cast<size_t>(snap.texRes);
    std::vector<uint8_t> roughRgba(pxCount * 4u);
    std::vector<uint8_t> metalRgba(pxCount * 4u);

    std::ostringstream js;
    js << "{"
       << "\"version\":1,"
       << "\"texRes\":" << snap.texRes << ","
       << "\"activeLayerId\":" << snap.activeLayerId << ","
       << "\"activeTool\":" << snap.activeTool << ","
       << "\"paintColor\":" << (snap.paintColor ? "true" : "false") << ","
       << "\"paintRough\":" << (snap.paintRough ? "true" : "false") << ","
       << "\"paintMetal\":" << (snap.paintMetal ? "true" : "false") << ","
       << "\"layers\":[";

    for (size_t li = 0; li < snap.layers.size(); ++li) {
        const auto& l = snap.layers[li];
        std::string cName = "layer_" + std::to_string(li) + "_color.png";
        std::string rName = "layer_" + std::to_string(li) + "_roughness.png";
        std::string mName = "layer_" + std::to_string(li) + "_metallic.png";

        // Encode lossless PNGs directly with row-0 = glReadPixels row-0 (no Y flip -> zero drift!)
        // Use compressionLevel = 1 (Z_BEST_SPEED) for faster background autosave
        auto cPng = encodePngRgba(snap.texRes, snap.texRes, l.colorRgba.data(), 1);
        writeBinaryFile(dirPath + "/" + cName, cPng.data(), cPng.size());

        for (size_t i = 0; i < pxCount; ++i) {
            uint8_t rv = l.matRgba[i * 4u + 0u];
            uint8_t ra = l.matRgba[i * 4u + 1u];
            roughRgba[i * 4u + 0u] = rv;
            roughRgba[i * 4u + 1u] = rv;
            roughRgba[i * 4u + 2u] = rv;
            roughRgba[i * 4u + 3u] = ra;

            uint8_t mv = l.matRgba[i * 4u + 2u];
            uint8_t ma = l.matRgba[i * 4u + 3u];
            metalRgba[i * 4u + 0u] = mv;
            metalRgba[i * 4u + 1u] = mv;
            metalRgba[i * 4u + 2u] = mv;
            metalRgba[i * 4u + 3u] = ma;
        }
        auto rPng = encodePngRgba(snap.texRes, snap.texRes, roughRgba.data(), 1);
        writeBinaryFile(dirPath + "/" + rName, rPng.data(), rPng.size());
        auto mPng = encodePngRgba(snap.texRes, snap.texRes, metalRgba.data(), 1);
        writeBinaryFile(dirPath + "/" + mName, mPng.data(), mPng.size());

        if (li > 0) js << ",";
        js << "{"
           << "\"id\":" << l.id << ","
           << "\"name\":\"" << escapeJsonStr(l.name) << "\","
           << "\"visible\":" << (l.visible ? "true" : "false") << ","
           << "\"opacity\":" << l.opacity << ","
           << "\"colorFile\":\"" << cName << "\","
           << "\"roughFile\":\"" << rName << "\","
           << "\"metalFile\":\"" << mName << "\""
           << "}";
    }
    js << "]}";

    std::string jsonStr = js.str();
    std::string tmpJson = dirPath + "/project.json.tmp";
    std::string dstJson = dirPath + "/project.json";
    if (!writeBinaryFile(tmpJson, reinterpret_cast<const uint8_t*>(jsonStr.data()), jsonStr.size())) {
        return false;
    }
    std::rename(tmpJson.c_str(), dstJson.c_str());
    return true;
}

bool PaintEngine::restoreAutosaveModelOnGl(const uint8_t* glbBytes, size_t size, int texRes) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!glReady_ || !glbBytes || size == 0) return false;
    PaintMesh parsed;
    std::string err;
    if (!loadGlb(glbBytes, size, parsed, err)) return false;

    int res = (texRes >= 2048) ? 2048 : 1024;
    texSize_ = res;
    mesh_ = std::move(parsed);
    bvh_.build(mesh_);
    buildPartIslandsLocked();
    aoCurvBaked_ = false;
    partMaskActiveMeta_ = false;
    if (!(useGpuEngine_ && gpu_.isReady())) {
        doc_.init(res, res, mesh_, nullptr);
    }
    renderer_.uploadMesh(mesh_);
    meshDirty_ = false;
    gpuQueue_.clear();

    if (gpu_.isReady()) {
        gpu_.beginRestoreLayers(res, res);
    }
    metaNextLayerId_ = 1;
    autosaveModelDirty_ = false;
    return true;
}

void PaintEngine::restoreAutosaveLayerOnGl(
    uint32_t id,
    const std::string& name,
    bool visible,
    float opacity,
    const uint8_t* colorRgba,
    const uint8_t* roughRgba,
    const uint8_t* metalRgba
) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!glReady_ || !gpu_.isReady()) return;
    gpu_.appendRestoredLayer(id, name, visible, opacity, colorRgba, roughRgba, metalRgba);
    metaNextLayerId_ = std::max(metaNextLayerId_, id + 1u);
}

void PaintEngine::finishRestoreAutosaveOnGl(uint32_t activeLayerId) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!glReady_ || !gpu_.isReady()) return;
    gpu_.finishRestoreLayers(activeLayerId, renderer_.meshVao(), renderer_.indexCount());
    cachedLayers_ = gpu_.getLayerSummaries();
    metaActiveLayerId_ = activeLayerId;
    gpuNeedsSync_ = false;
    texFullDirty_ = false;
    pendingCompositeDirty_.clear();
    texDirtyRect_.clear();
    camTarget_ = mesh_.bounds.center();
    camDist_ = std::max(mesh_.bounds.radius() * 3.1f, 1.8f);
    cursorValid_ = false;
}

void PaintEngine::resetNewProject(int texRes) {
    std::lock_guard<std::mutex> lock(mutex_);
    int res = (texRes >= 2048) ? 2048 : 1024;
    texSize_ = res;
    mesh_ = createStarterModel();
    bvh_.build(mesh_);
    buildPartIslandsLocked();
    aoCurvBaked_ = false;
    partMaskActiveMeta_ = false;
    doc_.init(res, res, mesh_, nullptr);
    cachedLayers_ = doc_.getLayerSummaries();
    metaActiveLayerId_ = doc_.activeLayerId();
    metaNextLayerId_ = static_cast<uint32_t>(doc_.layerCount()) + 1u;
    gpuQueue_.clear();
    meshDirty_ = true;
    texFullDirty_ = true;
    pendingCompositeDirty_.clear();
    texDirtyRect_.clear();
    gpuNeedsSync_ = true;
    autosaveModelDirty_ = true;
    camYaw_ = 0.6f;
    camPitch_ = 0.35f;
    camTarget_ = mesh_.bounds.center();
    camDist_ = std::max(mesh_.bounds.radius() * 3.1f, 1.8f);
    cursorValid_ = false;
}

} // namespace kp
