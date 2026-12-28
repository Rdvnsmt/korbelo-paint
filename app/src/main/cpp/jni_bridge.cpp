#include "PaintEngine.h"

#include <jni.h>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {

std::unique_ptr<kp::PaintEngine> gEngine;
std::mutex gJniCacheMutex;
jclass gSampledMatCls = nullptr;
jmethodID gSampledMatCtor = nullptr;

kp::PaintEngine& engine() {
    if (!gEngine) {
        gEngine = std::make_unique<kp::PaintEngine>();
    }
    return *gEngine;
}

jobject toSampledMaterial(JNIEnv* env, const kp::SampledMaterial& sm) {
    if (!sm.valid) return nullptr;
    std::lock_guard<std::mutex> lock(gJniCacheMutex);
    if (!gSampledMatCls) {
        jclass local = env->FindClass("com/korbelo/paint/SampledMaterial");
        if (!local) return nullptr;
        gSampledMatCls = static_cast<jclass>(env->NewGlobalRef(local));
        env->DeleteLocalRef(local);
        gSampledMatCtor = env->GetMethodID(gSampledMatCls, "<init>", "(FFFFF)V");
        if (!gSampledMatCtor) return nullptr;
    }
    return env->NewObject(gSampledMatCls, gSampledMatCtor, sm.r, sm.g, sm.b, sm.roughness, sm.metallic);
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeInit(JNIEnv*, jobject) {
    engine().initGL();
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeResize(JNIEnv*, jobject, jint w, jint h) {
    engine().resize(w, h);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeDraw(JNIEnv*, jobject) {
    engine().drawFrame();
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeDestroy(JNIEnv*, jobject) {
    if (gEngine) {
        gEngine->destroyGL();
    }
}

JNIEXPORT jobject JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeInspectModel(
    JNIEnv* env, jobject, jbyteArray dataArr, jstring extStr
) {
    if (!dataArr) return nullptr;
    jsize len = env->GetArrayLength(dataArr);
    std::vector<uint8_t> bytes(static_cast<size_t>(len));
    env->GetByteArrayRegion(dataArr, 0, len, reinterpret_cast<jbyte*>(bytes.data()));

    const char* extC = extStr ? env->GetStringUTFChars(extStr, nullptr) : "glb";
    std::string ext = extC ? extC : "glb";
    if (extStr && extC) env->ReleaseStringUTFChars(extStr, extC);

    std::string err;
    kp::UvAnalysis uv = engine().inspectModelBytes(bytes.data(), bytes.size(), ext, err);

    jclass cls = env->FindClass("com/korbelo/paint/UvAnalysis");
    if (!cls) return nullptr;
    jmethodID ctor = env->GetMethodID(cls, "<init>", "(ZZZFFZZIIILjava/lang/String;)V");
    if (!ctor) return nullptr;
    jstring jErr = env->NewStringUTF(err.c_str());
    return env->NewObject(
        cls, ctor,
        uv.hasUv, uv.hasVertexColor, uv.hasBaseTexture,
        uv.degenerateRatio, uv.overlapRatio,
        uv.outOfRange, uv.recommendAutoUv,
        uv.reasonCode, uv.vertexCount, uv.triangleCount,
        jErr
    );
}

JNIEXPORT jbyteArray JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeGetPendingEmbeddedTexture(JNIEnv* env, jobject) {
    std::vector<uint8_t> bytes = engine().getPendingEmbeddedTextureBytes(0);
    if (bytes.empty()) return nullptr;
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(bytes.size()));
    env->SetByteArrayRegion(arr, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
    return arr;
}

JNIEXPORT jbyteArray JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeGetPendingEmbeddedTextureKind(JNIEnv* env, jobject, jint kind) {
    std::vector<uint8_t> bytes = engine().getPendingEmbeddedTextureBytes(kind);
    if (bytes.empty()) return nullptr;
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(bytes.size()));
    env->SetByteArrayRegion(arr, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
    return arr;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeFinalizeImport(
    JNIEnv* env, jobject,
    jboolean useAutoUv, jboolean bakeColors, jint texResolution,
    jbyteArray decodedRgba, jint texW, jint texH, jint autoUvMode,
    jbyteArray mrRgba, jint mrW, jint mrH,
    jbyteArray normRgba, jint normW, jint normH,
    jbyteArray emRgba, jint emW, jint emH
) {
    auto copyArr = [&](jbyteArray arr, std::vector<uint8_t>& out) -> const uint8_t* {
        if (!arr) return nullptr;
        jsize len = env->GetArrayLength(arr);
        if (len <= 0) return nullptr;
        out.resize(static_cast<size_t>(len));
        env->GetByteArrayRegion(arr, 0, len, reinterpret_cast<jbyte*>(out.data()));
        return out.data();
    };
    std::vector<uint8_t> rgba, mr, norm, em;
    const uint8_t* ptr = copyArr(decodedRgba, rgba);
    const uint8_t* mrPtr = copyArr(mrRgba, mr);
    const uint8_t* normPtr = copyArr(normRgba, norm);
    const uint8_t* emPtr = copyArr(emRgba, em);
    return engine().finalizeImport(
        useAutoUv, bakeColors, texResolution,
        ptr, texW, texH, autoUvMode,
        mrPtr, mrW, mrH,
        normPtr, normW, normH,
        emPtr, emW, emH
    ) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeOrbit(JNIEnv*, jobject, jfloat dx, jfloat dy) {
    engine().orbit(dx, dy);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativePan(JNIEnv*, jobject, jfloat dx, jfloat dy) {
    engine().pan(dx, dy);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeZoom(JNIEnv*, jobject, jfloat scale) {
    engine().zoom(scale);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeFocus(JNIEnv*, jobject) {
    engine().focusCamera();
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetCameraPreset(JNIEnv*, jobject, jint preset) {
    engine().setCameraPreset(preset);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetCameraOptions(JNIEnv*, jobject, jfloat orbitSens, jboolean invertY) {
    engine().setCameraOptions(orbitSens, invertY == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBgColor(JNIEnv*, jobject, jfloat r, jfloat g, jfloat b) {
    engine().setBackgroundColor(r, g, b);
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeHitTest(JNIEnv*, jobject, jfloat x, jfloat y) {
    return engine().hitTestMesh(x, y) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jobject JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeStrokeDown(JNIEnv* env, jobject, jfloat x, jfloat y, jfloat p) {
    return toSampledMaterial(env, engine().strokeDown(x, y, p));
}

JNIEXPORT jobject JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeStrokeMove(JNIEnv* env, jobject, jfloat x, jfloat y, jfloat p) {
    return toSampledMaterial(env, engine().strokeMove(x, y, p));
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeStrokeUp(JNIEnv*, jobject) {
    engine().strokeUp();
}

JNIEXPORT jobject JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativePickMaterialOnGl(JNIEnv* env, jobject, jfloat x, jfloat y) {
    return toSampledMaterial(env, engine().pickMaterialOnGl(x, y));
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetUseGpuEngine(JNIEnv*, jobject, jboolean enabled) {
    engine().setUseGpuEngine(enabled == JNI_TRUE);
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeIsGpuEngineActive(JNIEnv*, jobject) {
    return engine().isGpuEngineActive() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetTextureResolution(JNIEnv*, jobject, jint res) {
    engine().setTextureResolution(res);
}

JNIEXPORT jint JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeGetTextureResolution(JNIEnv*, jobject) {
    return engine().getTextureResolution();
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeHover(JNIEnv*, jobject, jfloat x, jfloat y) {
    engine().hover(x, y);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeFill(JNIEnv*, jobject) {
    engine().fillActiveLayer();
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeUndo(JNIEnv*, jobject) {
    return engine().undo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeRedo(JNIEnv*, jobject) {
    return engine().redo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeCanUndo(JNIEnv*, jobject) {
    return engine().canUndo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeCanRedo(JNIEnv*, jobject) {
    return engine().canRedo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetTool(JNIEnv*, jobject, jint toolId) {
    engine().setTool(toolId);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushSize(JNIEnv*, jobject, jfloat px) {
    engine().setBrushSize(px);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushOpacity(JNIEnv*, jobject, jfloat op) {
    engine().setBrushOpacity(op);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBlendStrength(JNIEnv*, jobject, jfloat s) {
    engine().setBlendStrength(s);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushHardness(JNIEnv*, jobject, jfloat h) {
    engine().setBrushHardness(h);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushColor(JNIEnv*, jobject, jfloat r, jfloat g, jfloat b) {
    engine().setBrushColor(r, g, b);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushRoughness(JNIEnv*, jobject, jfloat r) {
    engine().setBrushRoughness(r);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushMetallic(JNIEnv*, jobject, jfloat m) {
    engine().setBrushMetallic(m);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushHeight(JNIEnv*, jobject, jfloat h) {
    engine().setBrushHeight(h);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushEmissive(JNIEnv*, jobject, jfloat r, jfloat g, jfloat b) {
    engine().setBrushEmissiveColor(r, g, b);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetChannelMask(JNIEnv*, jobject, jboolean c, jboolean r, jboolean m) {
    engine().setChannelMask(c, r, m);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetChannelMask5(JNIEnv*, jobject, jboolean c, jboolean r, jboolean m, jboolean h, jboolean e) {
    engine().setChannelMask5(c, r, m, h, e);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetPressureSettings(JNIEnv*, jobject, jboolean size, jboolean op) {
    engine().setPressureSettings(size, op);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetSymmetry(JNIEnv*, jobject, jboolean x, jboolean y, jboolean z) {
    engine().setSymmetry(x, y, z);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushTip(JNIEnv*, jobject, jint tipKind) {
    engine().setBrushTip(tipKind);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushSpacing(JNIEnv*, jobject, jfloat spacing) {
    engine().setBrushSpacing(spacing);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetBrushJitter(JNIEnv*, jobject, jfloat jitter) {
    engine().setBrushJitter(jitter);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetEnvRotation(JNIEnv*, jobject, jfloat deg) {
    engine().setEnvRotationDeg(deg);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetExposure(JNIEnv*, jobject, jfloat exp) {
    engine().setExposure(exp);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetViewMode(JNIEnv*, jobject, jint mode) {
    engine().setViewMode(mode);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetEnvPreset(JNIEnv*, jobject, jint preset) {
    engine().setEnvPreset(preset);
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSelectPartMask(JNIEnv*, jobject, jfloat x, jfloat y) {
    return engine().selectPartMaskAtScreen(x, y) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeClearPartMask(JNIEnv*, jobject) {
    engine().clearPartMask();
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeIsPartMaskActive(JNIEnv*, jobject) {
    return engine().isPartMaskActive() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeBakeAoCurvature(JNIEnv*, jobject) {
    engine().bakeAoCurvature();
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetSmartMask(JNIEnv*, jobject, jint mode, jfloat strength) {
    engine().setSmartMask(mode, strength);
}

JNIEXPORT jobjectArray JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeGetLayers(JNIEnv* env, jobject) {
    auto list = engine().getLayers();
    jclass cls = env->FindClass("com/korbelo/paint/LayerInfo");
    if (!cls) return nullptr;
    jmethodID ctor = env->GetMethodID(cls, "<init>", "(ILjava/lang/String;ZFZI)V");
    if (!ctor) return nullptr;

    jobjectArray arr = env->NewObjectArray(static_cast<jsize>(list.size()), cls, nullptr);
    for (size_t i = 0; i < list.size(); ++i) {
        const auto& l = list[i];
        jstring jname = env->NewStringUTF(l.name.c_str());
        jobject obj = env->NewObject(cls, ctor, static_cast<jint>(l.id), jname, l.visible, l.opacity, l.active, static_cast<jint>(l.blendMode));
        env->SetObjectArrayElement(arr, static_cast<jsize>(i), obj);
        env->DeleteLocalRef(jname);
        env->DeleteLocalRef(obj);
    }
    return arr;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeAddLayer(JNIEnv* env, jobject, jstring name) {
    const char* n = name ? env->GetStringUTFChars(name, nullptr) : "";
    bool ok = engine().addLayer(n ? n : "");
    if (name && n) env->ReleaseStringUTFChars(name, n);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeDeleteLayer(JNIEnv*, jobject, jint id) {
    return engine().deleteLayer(static_cast<uint32_t>(id)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetLayerVisible(JNIEnv*, jobject, jint id, jboolean vis) {
    return engine().setLayerVisible(static_cast<uint32_t>(id), vis) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetLayerOpacity(JNIEnv*, jobject, jint id, jfloat op) {
    return engine().setLayerOpacity(static_cast<uint32_t>(id), op) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetActiveLayer(JNIEnv*, jobject, jint id) {
    return engine().setActiveLayer(static_cast<uint32_t>(id)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeSetLayerBlendMode(JNIEnv*, jobject, jint id, jint mode) {
    return engine().setLayerBlendMode(static_cast<uint32_t>(id), mode) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeMoveLayer(JNIEnv*, jobject, jint id, jint delta) {
    return engine().moveLayer(static_cast<uint32_t>(id), delta) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeDuplicateLayer(JNIEnv*, jobject, jint id) {
    return engine().duplicateLayer(static_cast<uint32_t>(id)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeMergeLayerDown(JNIEnv*, jobject, jint id) {
    return engine().mergeLayerDown(static_cast<uint32_t>(id)) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jbyteArray JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeExportGlb(JNIEnv* env, jobject) {
    auto bytes = engine().exportGlbBytes();
    if (bytes.empty()) return nullptr;
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(bytes.size()));
    env->SetByteArrayRegion(arr, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
    return arr;
}

JNIEXPORT jbyteArray JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeExportPng(JNIEnv* env, jobject, jint channelKind) {
    auto bytes = engine().exportPngBytes(channelKind);
    if (bytes.empty()) return nullptr;
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(bytes.size()));
    env->SetByteArrayRegion(arr, 0, static_cast<jsize>(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
    return arr;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeCaptureAutosaveOnGl(JNIEnv*, jobject) {
    return engine().captureAutosaveOnGl() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeWriteAutosaveToDisk(JNIEnv* env, jobject, jstring dirPathStr) {
    if (!dirPathStr) return JNI_FALSE;
    const char* cstr = env->GetStringUTFChars(dirPathStr, nullptr);
    std::string dir = cstr ? cstr : "";
    env->ReleaseStringUTFChars(dirPathStr, cstr);
    return engine().writeAutosaveToDisk(dir) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeRestoreAutosaveModelOnGl(
    JNIEnv* env, jobject, jbyteArray glbArr, jint texRes
) {
    if (!glbArr) return JNI_FALSE;
    jsize len = env->GetArrayLength(glbArr);
    std::vector<uint8_t> bytes(static_cast<size_t>(len));
    env->GetByteArrayRegion(glbArr, 0, len, reinterpret_cast<jbyte*>(bytes.data()));
    return engine().restoreAutosaveModelOnGl(bytes.data(), bytes.size(), texRes) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeRestoreAutosaveLayerOnGl(
    JNIEnv* env, jobject,
    jint id, jstring nameStr, jboolean visible, jfloat opacity,
    jbyteArray colorArr, jbyteArray roughArr, jbyteArray metalArr
) {
    const char* n = nameStr ? env->GetStringUTFChars(nameStr, nullptr) : "";
    std::string name = n ? n : "";
    if (nameStr && n) env->ReleaseStringUTFChars(nameStr, n);

    std::vector<uint8_t> cBuf, rBuf, mBuf;
    const uint8_t* cPtr = nullptr;
    const uint8_t* rPtr = nullptr;
    const uint8_t* mPtr = nullptr;
    if (colorArr) {
        jsize len = env->GetArrayLength(colorArr);
        cBuf.resize(static_cast<size_t>(len));
        env->GetByteArrayRegion(colorArr, 0, len, reinterpret_cast<jbyte*>(cBuf.data()));
        cPtr = cBuf.data();
    }
    if (roughArr) {
        jsize len = env->GetArrayLength(roughArr);
        rBuf.resize(static_cast<size_t>(len));
        env->GetByteArrayRegion(roughArr, 0, len, reinterpret_cast<jbyte*>(rBuf.data()));
        rPtr = rBuf.data();
    }
    if (metalArr) {
        jsize len = env->GetArrayLength(metalArr);
        mBuf.resize(static_cast<size_t>(len));
        env->GetByteArrayRegion(metalArr, 0, len, reinterpret_cast<jbyte*>(mBuf.data()));
        mPtr = mBuf.data();
    }
    engine().restoreAutosaveLayerOnGl(static_cast<uint32_t>(id), name, visible == JNI_TRUE, opacity, cPtr, rPtr, mPtr);
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeFinishRestoreAutosaveOnGl(JNIEnv*, jobject, jint activeLayerId) {
    engine().finishRestoreAutosaveOnGl(static_cast<uint32_t>(activeLayerId));
}

JNIEXPORT void JNICALL
Java_com_korbelo_paint_PaintEngineBridge_nativeResetNewProject(JNIEnv*, jobject, jint texRes) {
    engine().resetNewProject(texRes);
}

} // extern "C"
