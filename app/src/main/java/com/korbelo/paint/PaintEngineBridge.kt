package com.korbelo.paint

data class UvAnalysis(
    val hasUv: Boolean,
    val hasVertexColor: Boolean,
    val hasBaseTexture: Boolean,
    val degenerateRatio: Float,
    val overlapRatio: Float,
    val outOfRange: Boolean,
    val recommendAutoUv: Boolean,
    val reasonCode: Int,
    val vertexCount: Int,
    val triangleCount: Int,
    val error: String
)

data class LayerInfo(
    val id: Int,
    val name: String,
    val visible: Boolean,
    val opacity: Float,
    val active: Boolean,
    val blendMode: Int = 0
)

data class SampledMaterial(
    val r: Float,
    val g: Float,
    val b: Float,
    val roughness: Float,
    val metallic: Float
)

object PaintEngineBridge {
    init {
        System.loadLibrary("korbelo_paint_engine")
    }

    const val TOOL_BRUSH = 0
    const val TOOL_ERASER = 1
    const val TOOL_EYEDROPPER = 2
    const val TOOL_FILL = 3
    const val TOOL_SMUDGE = 4
    const val TOOL_BLUR = 5

    const val VIEW_PBR = 0
    const val VIEW_BASE_COLOR = 1
    const val VIEW_ROUGHNESS = 2
    const val VIEW_METALLIC = 3
    const val VIEW_NORMAL = 4
    const val VIEW_EMISSIVE = 5
    const val VIEW_UV = 6

    const val PNG_BASE_COLOR = 0
    const val PNG_ROUGHNESS = 1
    const val PNG_METALLIC = 2
    const val PNG_METALLIC_ROUGHNESS = 3
    const val PNG_NORMAL = 4
    const val PNG_EMISSIVE = 5

    external fun nativeInit()
    external fun nativeResize(w: Int, h: Int)
    external fun nativeDraw()
    external fun nativeDestroy()

    external fun nativeInspectModel(data: ByteArray, ext: String): UvAnalysis?
    external fun nativeGetPendingEmbeddedTexture(): ByteArray?
    external fun nativeGetPendingEmbeddedTextureKind(kind: Int): ByteArray?
    external fun nativeFinalizeImport(
        useAutoUv: Boolean,
        bakeColors: Boolean,
        texResolution: Int,
        decodedRgba: ByteArray?,
        texW: Int,
        texH: Int,
        autoUvMode: Int = 0,
        mrRgba: ByteArray? = null,
        mrW: Int = 0,
        mrH: Int = 0,
        normRgba: ByteArray? = null,
        normW: Int = 0,
        normH: Int = 0,
        emRgba: ByteArray? = null,
        emW: Int = 0,
        emH: Int = 0
    ): Boolean

    external fun nativeOrbit(dx: Float, dy: Float)
    external fun nativePan(dx: Float, dy: Float)
    external fun nativeZoom(scale: Float)
    external fun nativeFocus()
    external fun nativeSetCameraPreset(preset: Int)
    external fun nativeSetCameraOptions(orbitSens: Float, invertY: Boolean)
    external fun nativeSetBgColor(r: Float, g: Float, b: Float)

    external fun nativeHitTest(x: Float, y: Float): Boolean
    external fun nativeStrokeDown(x: Float, y: Float, pressure: Float): SampledMaterial?
    external fun nativeStrokeMove(x: Float, y: Float, pressure: Float): SampledMaterial?
    external fun nativeStrokeUp()
    external fun nativePickMaterialOnGl(x: Float, y: Float): SampledMaterial?
    external fun nativeSetUseGpuEngine(enabled: Boolean)
    external fun nativeIsGpuEngineActive(): Boolean
    external fun nativeSetTextureResolution(res: Int)
    external fun nativeGetTextureResolution(): Int
    external fun nativeHover(x: Float, y: Float)
    external fun nativeFill()

    external fun nativeUndo(): Boolean
    external fun nativeRedo(): Boolean
    external fun nativeCanUndo(): Boolean
    external fun nativeCanRedo(): Boolean

    external fun nativeSetTool(toolId: Int)
    external fun nativeSetBrushSize(px: Float)
    external fun nativeSetBrushOpacity(op: Float)
    external fun nativeSetBlendStrength(strength: Float)
    external fun nativeSetBrushHardness(h: Float)
    external fun nativeSetBrushColor(r: Float, g: Float, b: Float)
    external fun nativeSetBrushRoughness(r: Float)
    external fun nativeSetBrushMetallic(m: Float)
    external fun nativeSetBrushHeight(h: Float)
    external fun nativeSetBrushEmissive(r: Float, g: Float, b: Float)
    external fun nativeSetChannelMask(paintColor: Boolean, paintRough: Boolean, paintMetal: Boolean)
    external fun nativeSetChannelMask5(
        paintColor: Boolean,
        paintRough: Boolean,
        paintMetal: Boolean,
        paintHeight: Boolean,
        paintEmissive: Boolean
    )
    external fun nativeSetPressureSettings(affectsSize: Boolean, affectsOpacity: Boolean)
    external fun nativeSetSymmetry(x: Boolean, y: Boolean, z: Boolean)
    external fun nativeSetBrushTip(tipKind: Int)
    external fun nativeSetBrushSpacing(spacing: Float)
    external fun nativeSetBrushJitter(jitter: Float)
    external fun nativeSetEnvRotation(deg: Float)
    external fun nativeSetExposure(exp: Float)
    external fun nativeSetViewMode(mode: Int)
    external fun nativeSetEnvPreset(preset: Int)

    external fun nativeSelectPartMask(x: Float, y: Float): Boolean
    external fun nativeClearPartMask()
    external fun nativeIsPartMaskActive(): Boolean

    external fun nativeBakeAoCurvature()
    external fun nativeSetSmartMask(mode: Int, strength: Float)

    external fun nativeGetLayers(): Array<LayerInfo>
    external fun nativeAddLayer(name: String): Boolean
    external fun nativeDeleteLayer(id: Int): Boolean
    external fun nativeSetLayerVisible(id: Int, visible: Boolean): Boolean
    external fun nativeSetLayerOpacity(id: Int, opacity: Float): Boolean
    external fun nativeSetLayerBlendMode(id: Int, mode: Int): Boolean
    external fun nativeMoveLayer(id: Int, delta: Int): Boolean
    external fun nativeDuplicateLayer(id: Int): Boolean
    external fun nativeMergeLayerDown(id: Int): Boolean
    external fun nativeSetActiveLayer(id: Int): Boolean

    external fun nativeExportGlb(): ByteArray?
    external fun nativeExportPng(channelKind: Int): ByteArray?

    external fun nativeCaptureAutosaveOnGl(): Boolean
    external fun nativeWriteAutosaveToDisk(dirPath: String): Boolean
    external fun nativeRestoreAutosaveModelOnGl(glbBytes: ByteArray, texRes: Int): Boolean
    external fun nativeRestoreAutosaveLayerOnGl(
        id: Int,
        name: String,
        visible: Boolean,
        opacity: Float,
        colorRgba: ByteArray?,
        roughRgba: ByteArray?,
        metalRgba: ByteArray?
    )
    external fun nativeFinishRestoreAutosaveOnGl(activeLayerId: Int)
    external fun nativeResetNewProject(texRes: Int)
}
