#pragma once

#include "Bvh.h"
#include "GpuPaintPipeline.h"
#include "MeshData.h"
#include "PaintDocument.h"
#include "PbrRenderer.h"
#include "VecMath.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace kp {

enum class BrushTool : int {
    Brush = 0,
    Eraser = 1,
    Eyedropper = 2,
    Fill = 3,
    Smudge = 4,
    Blur = 5
};

struct SampledMaterial {
    bool valid = false;
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float roughness = 0.5f;
    float metallic = 0.0f;
};

class PaintEngine {
public:
    PaintEngine();

    // GL lifecycle (called on GL thread)
    void initGL();
    void resize(int width, int height);
    void drawFrame();
    void destroyGL();

    // Model import (2-step: inspect -> user chooses UV/bake/res -> finalize)
    UvAnalysis inspectModelBytes(const uint8_t* data, size_t size, const std::string& ext, std::string& outErr);
    std::vector<uint8_t> getPendingEmbeddedTextureBytes(int kind = 0);
    bool finalizeImport(
        bool useAutoUv,
        bool bakeColors,
        int texResolution,
        const uint8_t* decodedTexRgba,
        int decodedTexW,
        int decodedTexH,
        int autoUvMode = 0,
        const uint8_t* decodedMrRgba = nullptr,
        int mrW = 0,
        int mrH = 0,
        const uint8_t* decodedNormRgba = nullptr,
        int normW = 0,
        int normH = 0,
        const uint8_t* decodedEmRgba = nullptr,
        int emW = 0,
        int emH = 0
    );

    // Camera
    void orbit(float dx, float dy);
    void pan(float dx, float dy);
    void zoom(float scaleFactor);
    void focusCamera();
    void setCameraPreset(int preset);
    void setCameraOptions(float orbitSens, bool invertY);

    // Viewport theme
    void setBackgroundColor(float r, float g, float b);

    // Hit test & brush interaction
    bool hitTestMesh(float sx, float sy);
    SampledMaterial strokeDown(float sx, float sy, float pressure);
    SampledMaterial strokeMove(float sx, float sy, float pressure);
    void strokeUp();
    SampledMaterial pickMaterialOnGl(float sx, float sy);
    void hover(float sx, float sy);
    void fillActiveLayer();

    // GPU engine toggle (safe fallback to CPU path preserved)
    void setUseGpuEngine(bool enabled);
    bool isGpuEngineActive();

    // Live texture resolution switch (1024 / 2048) preserving painted layers on GPU
    void setTextureResolution(int res);
    int getTextureResolution();

    // Undo / Redo
    bool undo();
    bool redo();
    bool canUndo();
    bool canRedo();

    // Tool & PBR material setters
    void setTool(int toolId);
    void setBrushSize(float px);
    void setBrushOpacity(float op);
    void setBlendStrength(float s);
    void setBrushHardness(float h);
    void setBrushColor(float r, float g, float b);
    void setBrushRoughness(float r);
    void setBrushMetallic(float m);
    void setBrushHeight(float h);
    void setBrushEmissiveColor(float r, float g, float b);
    void setChannelMask(bool paintColor, bool paintRough, bool paintMetal);
    void setChannelMask5(bool paintColor, bool paintRough, bool paintMetal, bool paintHeight, bool paintEmissive);
    void setPressureSettings(bool affectsSize, bool affectsOpacity);
    void setSymmetry(bool x, bool y, bool z);
    void setBrushTip(int tipKind);
    void setBrushSpacing(float spacing);
    void setBrushJitter(float jitter);
    void setEnvRotationDeg(float deg);
    void setExposure(float exp);
    void setViewMode(int mode);
    void setEnvPreset(int preset);

    // Part Mask (UV/connected mesh island)
    bool selectPartMaskAtScreen(float sx, float sy);
    void clearPartMask();
    bool isPartMaskActive();

    // AO & Curvature Bake + Smart Masks
    void bakeAoCurvature();
    void setSmartMask(int mode, float strength);

    // Layers
    std::vector<LayerSummary> getLayers();
    bool addLayer(const std::string& name);
    bool deleteLayer(uint32_t id);
    bool setLayerVisible(uint32_t id, bool visible);
    bool setLayerOpacity(uint32_t id, float opacity);
    bool setLayerBlendMode(uint32_t id, int mode);
    bool moveLayer(uint32_t id, int delta);
    bool duplicateLayer(uint32_t id);
    bool mergeLayerDown(uint32_t id);
    bool setActiveLayer(uint32_t id);

    // Export
    std::vector<uint8_t> exportGlbBytes();
    std::vector<uint8_t> exportPngBytes(int channelKind);

    // Autosave & GL Context Recovery
    bool captureAutosaveOnGl();
    bool writeAutosaveToDisk(const std::string& dirPath);
    bool restoreAutosaveModelOnGl(const uint8_t* glbBytes, size_t size, int texRes);
    void restoreAutosaveLayerOnGl(
        uint32_t id,
        const std::string& name,
        bool visible,
        float opacity,
        const uint8_t* colorRgba,
        const uint8_t* roughRgba,
        const uint8_t* metalRgba
    );
    void finishRestoreAutosaveOnGl(uint32_t activeLayerId);
    void resetNewProject(int texRes);

private:
    std::mutex mutex_;
    bool glReady_ = false;
    bool meshDirty_ = false;
    bool texFullDirty_ = false;
    DirtyRect pendingCompositeDirty_;
    DirtyRect texDirtyRect_;
    std::vector<uint32_t> scratchTris_;

    int viewW_ = 1280;
    int viewH_ = 720;

    // Camera spherical orbit state
    float camYaw_ = 0.6f;
    float camPitch_ = 0.35f;
    float camDist_ = 3.2f;
    Vec3 camTarget_{0.0f, 0.0f, 0.0f};
    float fovRad_ = 0.785398f; // 45 deg
    float orbitSensitivity_ = 1.0f;
    bool invertOrbitY_ = false;

    // Geometry & document
    PaintMesh mesh_;
    Bvh bvh_;
    PaintDocument doc_;
    PbrRenderer renderer_;
    GpuPaintPipeline gpu_;

    bool useGpuEngine_ = true;
    bool gpuNeedsSync_ = true;
    int texSize_ = 1024;
    int activeTexSizeLocked() const { return texSize_; }

    struct GpuCmd {
        enum class Type {
            BeginStroke, BeginSmudge, StampDab, StampSmudge, StampBlur, EndStroke, Fill,
            AddLayer, DeleteLayer, SetLayerVisible, SetLayerOpacity, SetLayerBlendMode,
            MoveLayer, DuplicateLayer, MergeLayerDown, SetActiveLayer,
            Undo, Redo, ResizeResolution,
            SetPartMask, ClearPartMask, UploadAoCurv
        };
        Type type = Type::StampDab;
        GpuDabParams dab;
        GpuFillParams fill;
        std::string str;
        uint32_t layerId = 0;
        int hitTx = 0;
        int hitTy = 0;
        bool flag = false;
        float fval = 1.0f;
        std::vector<uint32_t> maskIndices;
        std::vector<float> aoCurvBuf;
    };
    std::vector<GpuCmd> gpuQueue_;
    std::vector<LayerSummary> cachedLayers_;
    uint32_t metaNextLayerId_ = 3;
    uint32_t metaActiveLayerId_ = 2;

    bool autosaveModelDirty_ = true;
    struct AutosaveBuffer {
        bool valid = false;
        int texRes = 1024;
        uint32_t activeLayerId = 0;
        int activeTool = 0;
        bool paintColor = true;
        bool paintRough = true;
        bool paintMetal = true;
        std::vector<uint8_t> meshGlbBytes;
        std::vector<GpuPaintPipeline::GpuLayerDump> layers;
    };
    std::mutex autosaveMutex_;
    AutosaveBuffer autosaveBuf_;

    bool hasPendingModel_ = false;
    PaintMesh pendingMesh_;

    // Tool & Material state
    BrushTool tool_ = BrushTool::Brush;
    float brushSizePx_ = 36.0f;
    float brushOpacity_ = 0.9f;
    float blendStrength_ = 0.75f;
    float brushHardness_ = 0.65f;
    float brushR_ = 0.08f;
    float brushG_ = 0.72f;
    float brushB_ = 0.65f;
    float brushRoughness_ = 0.35f;
    float brushMetallic_ = 0.0f;
    float brushHeight_ = 0.90f;
    float brushEmR_ = 0.0f;
    float brushEmG_ = 0.85f;
    float brushEmB_ = 1.0f;

    bool paintColor_ = true;
    bool paintRoughness_ = true;
    bool paintMetallic_ = true;
    bool paintHeight_ = false;
    bool paintEmissive_ = false;
    bool pressureAffectsSize_ = true;
    bool pressureAffectsOpacity_ = true;

    bool symX_ = false;
    bool symY_ = false;
    bool symZ_ = false;
    int brushTip_ = 0;
    float brushSpacing_ = 0.15f;
    float brushJitter_ = 0.0f;
    uint32_t rngState_ = 0x12345678u;

    int smartMaskMode_ = 0;
    float smartMaskStrength_ = 0.7f;
    bool aoCurvBaked_ = false;
    bool partMaskActiveMeta_ = false;
    std::vector<uint32_t> triPartId_;

    float envRotationDeg_ = 0.0f;
    float exposure_ = 1.0f;
    int viewMode_ = 0;
    int envPreset_ = 0;

    // Stroke state
    bool strokeActive_ = false;
    float lastSx_ = 0.0f;
    float lastSy_ = 0.0f;
    float lastPressure_ = 1.0f;

    // Cursor preview state
    bool cursorValid_ = false;
    Vec3 cursorPos_{0.0f, 0.0f, 0.0f};
    Vec3 cursorNormal_{0.0f, 1.0f, 0.0f};
    float cursorWorldRadius_ = 0.08f;

    // Clear color
    float bgR_ = 0.086f;
    float bgG_ = 0.094f;
    float bgB_ = 0.114f;

    Vec3 getEyePos() const;
    Mat4 getViewMat() const;
    Mat4 getProjMat() const;
    Ray screenToRay(float sx, float sy) const;
    Ray screenToRay(float sx, float sy, const Mat4& invVp) const;
    bool screenToUvView(float sx, float sy, float& outU, float& outV, float& outSqPx) const;
    float screenPxToWorldRadius(float px, float hitDist) const;

    void applyDabLocked(float sx, float sy, float pressure, const Mat4& invVp, DirtyRect& outDirty);
    void enqueueGpuDabLocked(float sx, float sy, float pressure, const Mat4& invVp, float strokeAngle);
    void enqueueGpuDabAtWorldLocked(const Vec3& hitPos, const Vec3& hitNormal, float worldRad, float effSizePx, float effOpacity, float strokeAngle, int texW);
    void buildPartIslandsLocked();
    void computeAndQueueAoCurvatureLocked();
    float nextRand01();
    void drainGpuQueueLocked(DirtyRect& outDirty);
    void refreshCachedLayersLocked();
    SampledMaterial pickAtScreenLocked(float sx, float sy);
};

} // namespace kp
