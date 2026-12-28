#pragma once

#include "MeshData.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace kp {

struct PaintLayer {
    uint32_t id = 0;
    std::string name;
    bool visible = true;
    float opacity = 1.0f;
    int blendMode = 0; // 0=Normal, 1=Multiply, 2=Overlay, 3=Screen, 4=Add

    // RGBA8: RGB color + A coverage (0..255)
    std::vector<uint8_t> baseColor;
    // RG8: R = roughness (0=glossy, 255=matte), G = coverage A
    std::vector<uint8_t> roughness;
    // RG8: R = metallic (0=dielectric, 255=metal), G = coverage A
    std::vector<uint8_t> metallic;
    // Future modular extension:
    // std::vector<uint8_t> normal;
    // std::vector<uint8_t> height;
};

struct LayerSummary {
    uint32_t id = 0;
    std::string name;
    bool visible = true;
    float opacity = 1.0f;
    bool active = false;
    int blendMode = 0;
};

class PaintDocument {
public:
    static constexpr int kTileSize = 64;
    static constexpr int kMaxLayers = 12;
    static constexpr size_t kMaxUndoSteps = 30;

    void init(
        int width,
        int height,
        const PaintMesh& mesh,
        const std::vector<uint8_t>* bakedBaseColorRgba = nullptr,
        const std::vector<uint8_t>* bakedMetalRoughRgba = nullptr,
        const std::vector<uint8_t>* bakedNormalRgba = nullptr,
        const std::vector<uint8_t>* bakedEmissiveRgba = nullptr
    );

    int width() const { return width_; }
    int height() const { return height_; }
    int padRadius() const { return padRadius_; }

    const std::vector<uint8_t>& compositeBaseColor() const { return compBaseColor_; }
    // glTF MetallicRoughness packing: R=255 (AO unused), G=roughness, B=metallic, A=255
    const std::vector<uint8_t>& compositeMetalRough() const { return compMetalRough_; }

    // Layer management
    int layerCount() const { return static_cast<int>(layers_.size()); }
    int activeLayerIndex() const { return activeLayerIdx_; }
    uint32_t activeLayerId() const;
    PaintLayer* activeLayer();
    const PaintLayer* activeLayer() const;
    std::vector<LayerSummary> getLayerSummaries() const;

    bool addLayer(const std::string& name = "");
    bool deleteLayer(uint32_t id);
    bool setLayerVisible(uint32_t id, bool visible);
    bool setLayerOpacity(uint32_t id, float opacity);
    bool setActiveLayer(uint32_t id);

    // Fill active layer on enabled channels (respects island mask)
    DirtyRect fillActiveLayer(
        uint8_t r, uint8_t g, uint8_t b,
        uint8_t rough, uint8_t metal,
        float opacity,
        bool paintColor, bool paintRough, bool paintMetal
    );

    // Stroke tile-CoW undo management
    void beginStroke();
    void touchTileForPixel(int x, int y);
    void touchTilesInRect(int x0, int y0, int x1, int y1);
    void endStroke();

    bool canUndo() const { return !undoStack_.empty(); }
    bool canRedo() const { return !redoStack_.empty(); }
    bool undo(DirtyRect& outDirty);
    bool redo(DirtyRect& outDirty);

    // Composites dirty rect and applies precomputed seam dilation padding
    DirtyRect compositeDirtyRect(const DirtyRect& dirty);
    DirtyRect compositeFull();

    // Seam map access (1 = inside UV island, 0 = gutter)
    bool isInsideIsland(int x, int y) const {
        if (x < 0 || x >= width_ || y < 0 || y >= height_) return false;
        return islandMask_[static_cast<size_t>(y) * width_ + x] != 0;
    }

    const std::vector<uint8_t>& islandMask() const { return islandMask_; }
    const std::vector<int32_t>& nearestIslandIdx() const { return nearestIslandIdx_; }
    const std::vector<PaintLayer>& layers() const { return layers_; }
    const std::vector<uint8_t>& importedNormalRgba() const { return importedNormalRgba_; }
    const std::vector<uint8_t>& importedEmissiveRgba() const { return importedEmissiveRgba_; }

private:
    struct TileSnapshot {
        int tx = 0;
        int ty = 0;
        int w = 0;
        int h = 0;
        std::vector<uint8_t> color;
        std::vector<uint8_t> rough;
        std::vector<uint8_t> metal;
    };

    struct UndoRecord {
        enum class Kind { StrokeTiles, LayerAdd, LayerDelete };
        Kind kind = Kind::StrokeTiles;
        uint32_t layerId = 0;
        size_t layerPos = 0;
        std::vector<TileSnapshot> beforeTiles;
        std::vector<TileSnapshot> afterTiles;
        PaintLayer deletedOrAddedLayer;
    };

    int width_ = 0;
    int height_ = 0;
    int padRadius_ = 6;
    uint32_t nextLayerId_ = 1;
    int activeLayerIdx_ = 0;

    std::vector<PaintLayer> layers_;
    std::vector<uint8_t> compBaseColor_;
    std::vector<uint8_t> compMetalRough_;
    std::vector<uint8_t> importedNormalRgba_;
    std::vector<uint8_t> importedEmissiveRgba_;

    std::vector<uint8_t> islandMask_;
    std::vector<int32_t> nearestIslandIdx_;

    std::vector<UndoRecord> undoStack_;
    std::vector<UndoRecord> redoStack_;
    bool strokeActive_ = false;
    UndoRecord activeStroke_;
    std::unordered_map<uint64_t, size_t> strokeTileIndex_;

    void buildSeamMap(const PaintMesh& mesh);
    void captureTile(const PaintLayer& layer, int tx, int ty, TileSnapshot& out) const;
    void applyTile(PaintLayer& layer, const TileSnapshot& snap) const;
    int findLayerIndex(uint32_t id) const;
    void pushUndo(UndoRecord&& rec);
    DirtyRect expandTilesDirtyRect(const std::vector<TileSnapshot>& tiles) const;
    void applyDilationInRect(int x0, int y0, int x1, int y1);
};

} // namespace kp
