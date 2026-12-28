#pragma once

#include "MeshData.h"
#include "PaintDocument.h"
#include "VecMath.h"

#include <GLES3/gl3.h>
#include <cstdint>
#include <string>
#include <vector>

namespace kp {

struct GpuDabParams {
    Vec3 hitPos{0.0f, 0.0f, 0.0f};
    Vec3 hitNormal{0.0f, 1.0f, 0.0f};
    float worldRadius = 0.1f;
    float opacity = 0.9f;
    float hardness = 0.65f;
    float blurStep = 2.0f;
    int tipKind = 0; // 0=Round, 1=Square, 2=Grunge, 3=Scratches, 4=Speckle, 5=Pores
    float stampAngle = 0.0f;
    float r = 0.08f;
    float g = 0.72f;
    float b = 0.65f;
    float roughness = 0.35f;
    float metallic = 0.0f;
    float heightVal = 0.75f;
    float emR = 0.0f;
    float emG = 0.0f;
    float emB = 0.0f;
    bool erase = false;
    bool paintColor = true;
    bool paintRough = true;
    bool paintMetal = true;
    bool paintHeight = false;
    bool paintEmissive = false;
    int smartMaskMode = 0; // 0=Off, 1=Cavity/AO, 2=Edge/Curvature
    float smartMaskStrength = 0.7f;
    bool usePickup = false;
    bool is2dUv = false;
    float uvCenterX = 0.0f;
    float uvCenterY = 0.0f;
    float uvRadiusPx = 12.0f;
    DirtyRect dirtyRect;
    std::vector<uint32_t> triIndices;
};

struct GpuFillParams {
    float r = 0.08f;
    float g = 0.72f;
    float b = 0.65f;
    float roughness = 0.35f;
    float metallic = 0.0f;
    float heightVal = 0.75f;
    float emR = 0.0f;
    float emG = 0.0f;
    float emB = 0.0f;
    float opacity = 1.0f;
    bool paintColor = true;
    bool paintRough = true;
    bool paintMetal = true;
    bool paintHeight = false;
    bool paintEmissive = false;
    int smartMaskMode = 0;
    float smartMaskStrength = 0.7f;
};

class GpuPaintPipeline {
public:
    static constexpr int kMaxLayers = 12;
    static constexpr size_t kMaxUndoSteps = 25;
    static constexpr int kTipSize = 256;

    bool init();
    void destroy();
    bool isReady() const { return ready_; }

    int width() const { return width_; }
    int height() const { return height_; }

    GLuint displayBaseColorTex() const { return displayBaseColorTex_; }
    GLuint displayMetalRoughTex() const { return displayMetalRoughTex_; }
    GLuint displayNormalTex() const { return hasAnyNormalData() ? displayNormalTex_ : 0; }
    GLuint displayEmissiveTex() const { return hasAnyEmissiveLayer() ? displayEmissiveTex_ : 0; }
    GLuint partMaskTex() const { return partMaskActive_ ? partMaskTex_ : 0; }
    bool isPartMaskActive() const { return partMaskActive_; }
    bool hasHeightData() const { return hasAnyNormalData(); }
    bool hasEmissiveData() const { return hasAnyEmissiveLayer(); }
    bool hasBakedAoCurv() const { return hasBakedAoCurv_; }

    enum class DilationMode { None, FastNoMip, FullWithMip };

    // Initializes/resizes FBO textures and uploads all layers & seam lookup from CPU document.
    bool syncFromDocument(const PaintDocument& doc, bool runComposite = true);
    // Rasterizes the mesh directly in UV space into uvMaskTex_ (GL_R8) for exact GPU seam dilation.
    void buildGpuUvMask(GLuint meshVao, GLsizei indexCount);
    // Resizes all GPU layers & FBO targets using linear blit while preserving painted artwork.
    bool resizeCanvasPreservingLayers(int newW, int newH, GLuint meshVao, GLsizei indexCount);

    // Stroke operations (must be called on GL thread)
    void beginStroke();
    void beginSmudge(int tx, int ty);
    void stampDab(GLuint meshVbo, GLuint meshVao, GLsizei indexCount, const GpuDabParams& dab);
    void stampSmudge(GLuint meshVbo, GLuint meshVao, GLsizei indexCount, int hitTx, int hitTy, const GpuDabParams& dab);
    void stampBlur(GLuint meshVbo, GLuint meshVao, GLsizei indexCount, const GpuDabParams& dab);
    void endStroke();

    // Fill active layer on GPU with undo snapshot
    void fillActiveLayer(const GpuFillParams& params);

    // Layer compositing & seam dilation
    void compositeDirtyRect(const DirtyRect& rect, DilationMode mode);
    void compositeFull(bool runDilation);
    void ensureDilated();

    // Layer CRUD
    std::vector<LayerSummary> getLayerSummaries() const;
    bool addLayer(const std::string& name);
    bool deleteLayer(uint32_t id);
    bool setLayerVisible(uint32_t id, bool visible);
    bool setLayerOpacity(uint32_t id, float opacity);
    bool setLayerBlendMode(uint32_t id, int mode);
    bool moveLayer(uint32_t id, int delta);
    bool duplicateLayer(uint32_t id);
    bool mergeLayerDown(uint32_t id);
    bool setActiveLayer(uint32_t id);

    // Part Mask & Baked AO/Curvature
    void setPartMaskTriangles(GLuint meshVbo, const std::vector<uint32_t>& indices);
    void clearPartMask();
    void uploadBakedAoCurvFromVertices(const PaintMesh& mesh, const std::vector<float>& aoCurv2f);

    // Undo / Redo (dirty-rect RAM snapshots captured from GPU via glReadPixels)
    bool canUndo() const { return !undoStack_.empty(); }
    bool canRedo() const { return !redoStack_.empty(); }
    bool undo();
    bool redo();

    // Readbacks via glReadPixels
    bool readPixel(int x, int y, float& outR, float& outG, float& outB, float& outRough, float& outMetal);
    bool readCompositeBuffers(std::vector<uint8_t>& outBaseColorRgba, std::vector<uint8_t>& outMetalRoughRgba);
    bool readNormalBuffer(std::vector<uint8_t>& outNormalRgba);
    bool readEmissiveBuffer(std::vector<uint8_t>& outEmissiveRgba);

    // Autosave layer dump & restore (GL thread)
    struct GpuLayerDump {
        uint32_t id = 0;
        std::string name;
        bool visible = true;
        float opacity = 1.0f;
        int blendMode = 0;
        std::vector<uint8_t> colorRgba; // W*H*4
        std::vector<uint8_t> matRgba;   // W*H*4 (R=rough, G=roughA, B=metal, A=metalA)
    };
    bool readAllLayers(std::vector<GpuLayerDump>& outLayers, int& outW, int& outH, uint32_t& outActiveLayerId);
    void beginRestoreLayers(int w, int h);
    void appendRestoredLayer(
        uint32_t id,
        const std::string& name,
        bool visible,
        float opacity,
        const uint8_t* colorRgba,
        const uint8_t* roughRgba,
        const uint8_t* metalRgba
    );
    void finishRestoreLayers(uint32_t activeLayerId, GLuint meshVao, GLsizei indexCount);

private:
    struct GpuLayer {
        uint32_t id = 0;
        std::string name;
        bool visible = true;
        float opacity = 1.0f;
        int blendMode = 0;
        GLuint texColor = 0;    // RGBA8: RGB + coverage A
        GLuint texMat = 0;      // RGBA8: R=rough, G=roughA, B=metal, A=metalA
        GLuint texHeight = 0;   // RGBA8 lazy: R=height (0.5 neutral), A=coverage
        GLuint texEmissive = 0; // RGBA8 lazy: RGB=emissive, A=coverage
    };

    struct RectSnapshot {
        DirtyRect rect;
        std::vector<uint8_t> colorBytes;
        std::vector<uint8_t> matBytes;
        std::vector<uint8_t> heightBytes;
        std::vector<uint8_t> emissiveBytes;
        bool hadHeight = false;
        bool hadEmissive = false;
    };

    struct GpuUndoRecord {
        enum class Kind { StrokeRect, LayerAdd, LayerDelete };
        Kind kind = Kind::StrokeRect;
        uint32_t layerId = 0;
        size_t layerPos = 0;
        RectSnapshot before;
        RectSnapshot after;
        // For layer add/delete undo, store full layer bytes in RAM
        std::string layerName;
        bool layerVisible = true;
        float layerOpacity = 1.0f;
        std::vector<uint8_t> fullColorBytes;
        std::vector<uint8_t> fullMatBytes;
    };

    bool ready_ = false;
    int width_ = 0;
    int height_ = 0;
    int maxTexSize_ = 4096;
    uint32_t nextLayerId_ = 1;
    int activeLayerIdx_ = 0;
    bool dilationDirty_ = false;
    bool displayMipmapsValid_ = false;
    bool displayUsingMipmaps_ = true;

    std::vector<GpuLayer> layers_;

    // Shader programs
    GLuint dabProgram_ = 0;
    GLuint extraDabProgram_ = 0;
    GLuint dab2dProgram_ = 0;
    GLuint extraDab2dProgram_ = 0;
    GLuint maskProgram_ = 0;
    GLuint blurProgram_ = 0;
    GLuint fillProgram_ = 0;
    GLuint extraFillProgram_ = 0;
    GLuint compositeProgram_ = 0;
    GLuint heightCompProgram_ = 0;
    GLuint emissiveCompProgram_ = 0;
    GLuint heightToNormalProgram_ = 0;
    GLuint dilateProgram_ = 0;
    GLuint dilateSingleProgram_ = 0;
    GLuint bakeRasterProgram_ = 0;
    GLuint smudgePickupProgram_ = 0;
    GLuint emptyVao_ = 0;
    GLuint dabVao_ = 0;
    GLuint dabIbo_ = 0;
    GLuint boundMeshVbo_ = 0;

    // Shared FBOs & ping-pong / display / backup textures
    GLuint fboWork_ = 0;
    GLuint fboRead_ = 0;

    GLuint scratchColorTex_ = 0;
    GLuint scratchMatTex_ = 0;

    GLuint compBaseColorTex_ = 0;
    GLuint compMetalRoughTex_ = 0;
    GLuint displayBaseColorTex_ = 0;
    GLuint displayMetalRoughTex_ = 0;

    GLuint backupColorTex_ = 0;
    GLuint backupMatTex_ = 0;

    // Lazy height/normal & emissive textures
    GLuint compHeightTex_ = 0;
    GLuint scratchHeightTex_ = 0;
    GLuint displayNormalTex_ = 0;
    GLuint backupHeightTex_ = 0;
    GLuint baseNormalTex_ = 0; // Optional imported tangent-space normal map

    GLuint compEmissiveTex_ = 0;
    GLuint scratchEmissiveTex_ = 0;
    GLuint displayEmissiveTex_ = 0;
    GLuint backupEmissiveTex_ = 0;

    GLuint uvMaskTex_ = 0;     // Exact GPU-rasterized UV island mask (GL_R8)
    GLuint partMaskTex_ = 0;   // Optional UV/part mask (GL_R8)
    bool partMaskActive_ = false;
    GLuint bakedAoCurvTex_ = 0; // RGBA8: R=AO, G=Curvature
    bool hasBakedAoCurv_ = false;
    GLuint defaultWhiteTex_ = 0; // 1x1 white fallback for masks
    GLuint dilMaskA_ = 0;      // Ping-pong mask A for 8-pass GPU dilation (GL_R8)
    GLuint dilMaskB_ = 0;      // Ping-pong mask B for 8-pass GPU dilation (GL_R8)
    GLuint smudgePickupColorTex_ = 0; // 1x1 GPU smudge pickup color
    GLuint smudgePickupMatTex_ = 0;   // 1x1 GPU smudge pickup metal/rough
    GLuint brushTipTex_ = 0;   // 256x256 GL_R8 procedural alpha stamp
    float cachedTipHardness_ = -1.0f;
    int cachedTipKind_ = -1;

    // Dab uniforms
    GLint uDabHitPos_ = -1;
    GLint uDabHitNormal_ = -1;
    GLint uDabTangent_ = -1;
    GLint uDabBitangent_ = -1;
    GLint uDabWorldRadius_ = -1;
    GLint uDabOpacity_ = -1;
    GLint uDabColor_ = -1;
    GLint uDabRough_ = -1;
    GLint uDabMetal_ = -1;
    GLint uDabErase_ = -1;
    GLint uDabPaintColor_ = -1;
    GLint uDabPaintRough_ = -1;
    GLint uDabPaintMetal_ = -1;
    GLint uDabUsePickup_ = -1;
    GLint uDabUsePartMask_ = -1;
    GLint uDabSmartMaskMode_ = -1;
    GLint uDabSmartMaskStr_ = -1;
    GLint uDabTip_ = -1;
    GLint uDabScratchColor_ = -1;
    GLint uDabScratchMat_ = -1;
    GLint uDabPickupColor_ = -1;
    GLint uDabPickupMat_ = -1;
    GLint uDabPartMask_ = -1;
    GLint uDabAoCurv_ = -1;

    // Extra Dab uniforms (Height + Emissive)
    GLint uEDabHitPos_ = -1;
    GLint uEDabHitNormal_ = -1;
    GLint uEDabTangent_ = -1;
    GLint uEDabBitangent_ = -1;
    GLint uEDabWorldRadius_ = -1;
    GLint uEDabOpacity_ = -1;
    GLint uEDabHeight_ = -1;
    GLint uEDabEmissive_ = -1;
    GLint uEDabErase_ = -1;
    GLint uEDabPaintHeight_ = -1;
    GLint uEDabPaintEmissive_ = -1;
    GLint uEDabUsePartMask_ = -1;
    GLint uEDabSmartMaskMode_ = -1;
    GLint uEDabSmartMaskStr_ = -1;
    GLint uEDabTip_ = -1;
    GLint uEDabScratchHeight_ = -1;
    GLint uEDabScratchEm_ = -1;
    GLint uEDabPartMask_ = -1;
    GLint uEDabAoCurv_ = -1;

    // 2D UV Dab uniforms
    GLint uD2Center_ = -1;
    GLint uD2Radius_ = -1;
    GLint uD2RotCS_ = -1;
    GLint uD2Opacity_ = -1;
    GLint uD2Color_ = -1;
    GLint uD2Rough_ = -1;
    GLint uD2Metal_ = -1;
    GLint uD2Erase_ = -1;
    GLint uD2PaintColor_ = -1;
    GLint uD2PaintRough_ = -1;
    GLint uD2PaintMetal_ = -1;
    GLint uD2UsePartMask_ = -1;
    GLint uD2SmartMaskMode_ = -1;
    GLint uD2SmartMaskStr_ = -1;
    GLint uD2Tip_ = -1;
    GLint uD2UvMask_ = -1;
    GLint uD2ScratchColor_ = -1;
    GLint uD2ScratchMat_ = -1;
    GLint uD2PartMask_ = -1;
    GLint uD2AoCurv_ = -1;

    // 2D UV Extra Dab uniforms (Height + Emissive)
    GLint uED2Center_ = -1;
    GLint uED2Radius_ = -1;
    GLint uED2RotCS_ = -1;
    GLint uED2Opacity_ = -1;
    GLint uED2Height_ = -1;
    GLint uED2Emissive_ = -1;
    GLint uED2Erase_ = -1;
    GLint uED2PaintHeight_ = -1;
    GLint uED2PaintEmissive_ = -1;
    GLint uED2UsePartMask_ = -1;
    GLint uED2SmartMaskMode_ = -1;
    GLint uED2SmartMaskStr_ = -1;
    GLint uED2Tip_ = -1;
    GLint uED2UvMask_ = -1;
    GLint uED2ScratchHeight_ = -1;
    GLint uED2ScratchEm_ = -1;
    GLint uED2PartMask_ = -1;
    GLint uED2AoCurv_ = -1;

    // Blur uniforms
    GLint uBlurHitPos_ = -1;
    GLint uBlurHitNormal_ = -1;
    GLint uBlurWorldRadius_ = -1;
    GLint uBlurStrength_ = -1;
    GLint uBlurStep_ = -1;
    GLint uBlurPaintColor_ = -1;
    GLint uBlurPaintRough_ = -1;
    GLint uBlurPaintMetal_ = -1;
    GLint uBlurTip_ = -1;
    GLint uBlurScratchColor_ = -1;
    GLint uBlurScratchMat_ = -1;
    GLint uBlurCompBase_ = -1;
    GLint uBlurCompMR_ = -1;
    GLint uBlurUvMask_ = -1;

    // Smudge pickup uniforms & state
    GLint uSmudgeSrcBase_ = -1;
    GLint uSmudgeSrcMR_ = -1;
    GLint uSmudgeSampleCoord_ = -1;
    bool smudgeHasPickup_ = false;

    // Fill uniforms
    GLint uFillColor_ = -1;
    GLint uFillRough_ = -1;
    GLint uFillMetal_ = -1;
    GLint uFillOpacity_ = -1;
    GLint uFillPaintColor_ = -1;
    GLint uFillPaintRough_ = -1;
    GLint uFillPaintMetal_ = -1;
    GLint uFillUsePartMask_ = -1;
    GLint uFillSmartMaskMode_ = -1;
    GLint uFillSmartMaskStr_ = -1;
    GLint uFillUvMask_ = -1;
    GLint uFillScratchColor_ = -1;
    GLint uFillScratchMat_ = -1;
    GLint uFillPartMask_ = -1;
    GLint uFillAoCurv_ = -1;

    // Extra Fill uniforms
    GLint uEFillHeight_ = -1;
    GLint uEFillEmissive_ = -1;
    GLint uEFillOpacity_ = -1;
    GLint uEFillPaintHeight_ = -1;
    GLint uEFillPaintEmissive_ = -1;
    GLint uEFillUsePartMask_ = -1;
    GLint uEFillSmartMaskMode_ = -1;
    GLint uEFillSmartMaskStr_ = -1;
    GLint uEFillUvMask_ = -1;
    GLint uEFillScratchHeight_ = -1;
    GLint uEFillScratchEm_ = -1;
    GLint uEFillPartMask_ = -1;
    GLint uEFillAoCurv_ = -1;

    // Composite uniforms
    GLint uCompLayerColor_ = -1;
    GLint uCompLayerMat_ = -1;
    GLint uCompScratchBase_ = -1;
    GLint uCompScratchMR_ = -1;
    GLint uCompOpacity_ = -1;
    GLint uCompBlendMode_ = -1;

    // Height & Emissive composite / Sobel uniforms
    GLint uHCompLayer_ = -1;
    GLint uHCompScratch_ = -1;
    GLint uHCompOpacity_ = -1;
    GLint uECompLayer_ = -1;
    GLint uECompScratch_ = -1;
    GLint uECompOpacity_ = -1;
    GLint uH2NSrc_ = -1;
    GLint uH2NStrength_ = -1;
    GLint uH2NUvMask_ = -1;
    GLint uH2NBaseNormal_ = -1;
    GLint uH2NHasBaseNormal_ = -1;

    // Dilate uniforms (8-pass ping-pong GPU edge padding)
    GLint uDilSrcBase_ = -1;
    GLint uDilSrcMR_ = -1;
    GLint uDilSrcMask_ = -1;
    GLint uDil1SrcTex_ = -1;
    GLint uDil1SrcMask_ = -1;

    // Undo / Redo state
    bool strokeActive_ = false;
    uint32_t strokeLayerId_ = 0;
    DirtyRect strokeDirtyRect_;
    std::vector<GpuUndoRecord> undoStack_;
    std::vector<GpuUndoRecord> redoStack_;

    GLuint compileShader(GLenum type, const char* src);
    GLuint linkProgram(const char* vs, const char* fs);
    GLuint createRgba8Tex(int w, int h, const void* data = nullptr, bool mipmaps = false);
    GLuint createR8Tex(int w, int h);
    void detachFboAttachments();
    bool checkFboStatus(const char* tag);
    void logGlError(const char* tag);
    void releaseCanvasResources();
    void updateBrushTip(int tipKind, float hardness);
    bool hasAnyHeightLayer() const;
    bool hasAnyNormalData() const { return (baseNormalTex_ != 0 && displayNormalTex_ != 0) || hasAnyHeightLayer(); }
    bool hasAnyEmissiveLayer() const;
    void ensureHeightResources();
    void ensureEmissiveResources();
    void ensureLayerHeightTex(GpuLayer& layer);
    void ensureLayerEmissiveTex(GpuLayer& layer);
    void compositeHeightAndNormal(const DirtyRect& r, int dilatePasses = 4);
    void compositeEmissive(const DirtyRect& r, int dilatePasses = 4);
    void computeStampFrame(const Vec3& normal, float angle, Vec3& outT, Vec3& outB) const;
    void stampDab2D(const GpuDabParams& dab);
    int findLayerIndex(uint32_t id) const;
    void blitPairRect(GLuint srcTex0, GLuint srcTex1, GLuint dstTex0, GLuint dstTex1, const DirtyRect& r);
    void blitSingleRect(GLuint srcTex, GLuint dstTex, const DirtyRect& r);
    void setDisplayTexMipFilter(bool useMipmaps);
    void bindDabGeometry(GLuint meshVbo, GLuint fallbackVao, GLsizei fallbackIndexCount, const std::vector<uint32_t>& indices, GLsizei& outCount);
    void runDilationPass(const DirtyRect* optRect, int passes = 8, bool generateMipmaps = true);
    void dilateSingleTex(GLuint targetTex, GLuint scratchTex, const DirtyRect& rect, int passes = 4);
    void readTexRect(GLuint tex, const DirtyRect& r, std::vector<uint8_t>& out);
    void writeTexRect(GLuint tex, const DirtyRect& r, const std::vector<uint8_t>& data);
    void pushUndo(GpuUndoRecord&& rec);
};

} // namespace kp
