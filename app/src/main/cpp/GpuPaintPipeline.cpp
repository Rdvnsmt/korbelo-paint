#include "GpuPaintPipeline.h"

#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "KorbeloPaintGPU", __VA_ARGS__)

namespace kp {

namespace {

constexpr const char* kFullscreenVert = R"(#version 300 es
precision highp float;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                  (gl_VertexID == 2) ? 3.0 : -1.0);
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

// Maps mesh UVs directly to FBO NDC so v=0 maps to gl_FragCoord.y=0 (row 0 = top of PNG).
constexpr const char* kDabVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;

out vec3 vWorldPos;
out vec3 vWorldNormal;

void main() {
    vWorldPos = aPos;
    vWorldNormal = aNormal;
    gl_Position = vec4(aUv.x * 2.0 - 1.0, aUv.y * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* kMaskFrag = R"(#version 300 es
precision highp float;
layout(location = 0) out vec4 outMask;
void main() {
    outMask = vec4(1.0, 1.0, 1.0, 1.0);
}
)";

constexpr const char* kDabFrag = R"(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vWorldNormal;

uniform vec3 uHitPos;
uniform vec3 uHitNormal;
uniform vec3 uTangent;
uniform vec3 uBitangent;
uniform float uWorldRadius;
uniform float uOpacity;
uniform vec3 uColor;
uniform float uRough;
uniform float uMetal;
uniform int uErase;
uniform int uPaintColor;
uniform int uPaintRough;
uniform int uPaintMetal;
uniform int uUsePickup;
uniform int uUsePartMask;
uniform int uSmartMaskMode;
uniform float uSmartMaskStr;

uniform sampler2D uBrushTip;
uniform sampler2D uScratchColor;
uniform sampler2D uScratchMat;
uniform sampler2D uPickupColor;
uniform sampler2D uPickupMat;
uniform sampler2D uPartMask;
uniform sampler2D uAoCurv;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outMat;

void main() {
    float nFade = smoothstep(-0.62, -0.18, dot(normalize(vWorldNormal), uHitNormal));
    if (nFade <= 0.002) discard;

    vec3 rel = vWorldPos - uHitPos;
    float dNorm = length(rel) / max(uWorldRadius, 1e-5);
    if (dNorm >= 1.05) discard;

    vec2 proj = vec2(dot(rel, uTangent), dot(rel, uBitangent)) / max(uWorldRadius, 1e-5);
    vec2 tipUv = proj * 0.5 + 0.5;
    if (tipUv.x < 0.0 || tipUv.x > 1.0 || tipUv.y < 0.0 || tipUv.y > 1.0) discard;

    ivec2 coord = ivec2(gl_FragCoord.xy);
    float partM = (uUsePartMask != 0) ? texelFetch(uPartMask, coord, 0).r : 1.0;
    if (partM < 0.02) discard;

    float smartM = 1.0;
    if (uSmartMaskMode == 1) {
        float ao = texelFetch(uAoCurv, coord, 0).r;
        float cav = (1.0 - ao) * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.10, 0.65, cav);
    } else if (uSmartMaskMode == 2) {
        float curv = texelFetch(uAoCurv, coord, 0).g;
        float ed = curv * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.12, 0.65, ed);
    }

    float tip = texture(uBrushTip, tipUv).r;
    float aa = max(fwidth(dNorm), 0.015);
    float edgeAA = 1.0 - smoothstep(1.0 - aa, 1.0 + aa * 0.25, dNorm);
    float srcA = tip * edgeAA * nFade * partM * smartM * uOpacity;
    if (srcA <= 0.002) discard;

    vec3 paintCol = uColor;
    float paintRough = uRough;
    float paintMetal = uMetal;
    if (uUsePickup != 0) {
        paintCol = texelFetch(uPickupColor, ivec2(0), 0).rgb;
        vec4 pm = texelFetch(uPickupMat, ivec2(0), 0);
        paintRough = pm.g;
        paintMetal = pm.b;
    }

    vec4 dstC = texelFetch(uScratchColor, coord, 0);
    vec4 dstM = texelFetch(uScratchMat, coord, 0);

    vec4 resC = dstC;
    vec4 resM = dstM;

    if (uErase != 0) {
        float keep = 1.0 - srcA;
        if (uPaintColor != 0) resC.a *= keep;
        if (uPaintRough != 0) resM.g *= keep;
        if (uPaintMetal != 0) resM.a *= keep;
    } else {
        if (uPaintColor != 0) {
            float outA = srcA + dstC.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resC.rgb = (paintCol * srcA + dstC.rgb * dstC.a * (1.0 - srcA)) / outA;
                resC.a = outA;
            }
        }
        if (uPaintRough != 0) {
            float outA = srcA + dstM.g * (1.0 - srcA);
            if (outA > 1e-4) {
                resM.r = (paintRough * srcA + dstM.r * dstM.g * (1.0 - srcA)) / outA;
                resM.g = outA;
            }
        }
        if (uPaintMetal != 0) {
            float outA = srcA + dstM.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resM.b = (paintMetal * srcA + dstM.b * dstM.a * (1.0 - srcA)) / outA;
                resM.a = outA;
            }
        }
    }

    outColor = resC;
    outMat = resM;
}
)";

constexpr const char* kExtraDabFrag = R"(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vWorldNormal;

uniform vec3 uHitPos;
uniform vec3 uHitNormal;
uniform vec3 uTangent;
uniform vec3 uBitangent;
uniform float uWorldRadius;
uniform float uOpacity;
uniform float uHeightVal;
uniform vec3 uEmissive;
uniform int uErase;
uniform int uPaintHeight;
uniform int uPaintEmissive;
uniform int uUsePartMask;
uniform int uSmartMaskMode;
uniform float uSmartMaskStr;

uniform sampler2D uBrushTip;
uniform sampler2D uScratchHeight;
uniform sampler2D uScratchEm;
uniform sampler2D uPartMask;
uniform sampler2D uAoCurv;

layout(location = 0) out vec4 outHeight;
layout(location = 1) out vec4 outEm;

void main() {
    float nFade = smoothstep(-0.62, -0.18, dot(normalize(vWorldNormal), uHitNormal));
    if (nFade <= 0.002) discard;

    vec3 rel = vWorldPos - uHitPos;
    float dNorm = length(rel) / max(uWorldRadius, 1e-5);
    if (dNorm >= 1.05) discard;

    vec2 proj = vec2(dot(rel, uTangent), dot(rel, uBitangent)) / max(uWorldRadius, 1e-5);
    vec2 tipUv = proj * 0.5 + 0.5;
    if (tipUv.x < 0.0 || tipUv.x > 1.0 || tipUv.y < 0.0 || tipUv.y > 1.0) discard;

    ivec2 coord = ivec2(gl_FragCoord.xy);
    float partM = (uUsePartMask != 0) ? texelFetch(uPartMask, coord, 0).r : 1.0;
    if (partM < 0.02) discard;

    float smartM = 1.0;
    if (uSmartMaskMode == 1) {
        float ao = texelFetch(uAoCurv, coord, 0).r;
        float cav = (1.0 - ao) * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.10, 0.65, cav);
    } else if (uSmartMaskMode == 2) {
        float curv = texelFetch(uAoCurv, coord, 0).g;
        float ed = curv * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.12, 0.65, ed);
    }

    float tip = texture(uBrushTip, tipUv).r;
    float aa = max(fwidth(dNorm), 0.015);
    float edgeAA = 1.0 - smoothstep(1.0 - aa, 1.0 + aa * 0.25, dNorm);
    float srcA = tip * edgeAA * nFade * partM * smartM * uOpacity;
    if (srcA <= 0.002) discard;

    vec4 dstH = texelFetch(uScratchHeight, coord, 0);
    vec4 dstE = texelFetch(uScratchEm, coord, 0);
    vec4 resH = dstH;
    vec4 resE = dstE;

    if (uErase != 0) {
        float keep = 1.0 - srcA;
        if (uPaintHeight != 0) resH.a *= keep;
        if (uPaintEmissive != 0) resE.a *= keep;
    } else {
        if (uPaintHeight != 0) {
            float outA = srcA + dstH.a * (1.0 - srcA);
            if (outA > 1e-4) {
                float hv = (uHeightVal * srcA + dstH.r * dstH.a * (1.0 - srcA)) / outA;
                resH = vec4(hv, hv, hv, outA);
            }
        }
        if (uPaintEmissive != 0) {
            float outA = srcA + dstE.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resE.rgb = (uEmissive * srcA + dstE.rgb * dstE.a * (1.0 - srcA)) / outA;
                resE.a = outA;
            }
        }
    }

    outHeight = resH;
    outEm = resE;
}
)";

constexpr const char* kDab2dFrag = R"(#version 300 es
precision highp float;

uniform vec2 uCenterPx;
uniform float uRadiusPx;
uniform vec2 uRotCS;
uniform float uOpacity;
uniform vec3 uColor;
uniform float uRough;
uniform float uMetal;
uniform int uErase;
uniform int uPaintColor;
uniform int uPaintRough;
uniform int uPaintMetal;
uniform int uUsePartMask;
uniform int uSmartMaskMode;
uniform float uSmartMaskStr;

uniform sampler2D uBrushTip;
uniform sampler2D uUvMask;
uniform sampler2D uScratchColor;
uniform sampler2D uScratchMat;
uniform sampler2D uPartMask;
uniform sampler2D uAoCurv;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outMat;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    if (texelFetch(uUvMask, coord, 0).r < 0.5) discard;
    float partM = (uUsePartMask != 0) ? texelFetch(uPartMask, coord, 0).r : 1.0;
    if (partM < 0.02) discard;

    vec2 rel = (gl_FragCoord.xy - uCenterPx) / max(uRadiusPx, 1.0);
    float dNorm = length(rel);
    if (dNorm >= 1.05) discard;
    vec2 rotRel = vec2(rel.x * uRotCS.x - rel.y * uRotCS.y, rel.x * uRotCS.y + rel.y * uRotCS.x);
    vec2 tipUv = rotRel * 0.5 + 0.5;
    if (tipUv.x < 0.0 || tipUv.x > 1.0 || tipUv.y < 0.0 || tipUv.y > 1.0) discard;

    float smartM = 1.0;
    if (uSmartMaskMode == 1) {
        float ao = texelFetch(uAoCurv, coord, 0).r;
        float cav = (1.0 - ao) * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.10, 0.65, cav);
    } else if (uSmartMaskMode == 2) {
        float curv = texelFetch(uAoCurv, coord, 0).g;
        float ed = curv * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.12, 0.65, ed);
    }

    float tip = texture(uBrushTip, tipUv).r;
    float edgeAA = 1.0 - smoothstep(0.95, 1.02, dNorm);
    float srcA = tip * edgeAA * partM * smartM * uOpacity;
    if (srcA <= 0.002) discard;

    vec4 dstC = texelFetch(uScratchColor, coord, 0);
    vec4 dstM = texelFetch(uScratchMat, coord, 0);
    vec4 resC = dstC;
    vec4 resM = dstM;

    if (uErase != 0) {
        float keep = 1.0 - srcA;
        if (uPaintColor != 0) resC.a *= keep;
        if (uPaintRough != 0) resM.g *= keep;
        if (uPaintMetal != 0) resM.a *= keep;
    } else {
        if (uPaintColor != 0) {
            float outA = srcA + dstC.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resC.rgb = (uColor * srcA + dstC.rgb * dstC.a * (1.0 - srcA)) / outA;
                resC.a = outA;
            }
        }
        if (uPaintRough != 0) {
            float outA = srcA + dstM.g * (1.0 - srcA);
            if (outA > 1e-4) {
                resM.r = (uRough * srcA + dstM.r * dstM.g * (1.0 - srcA)) / outA;
                resM.g = outA;
            }
        }
        if (uPaintMetal != 0) {
            float outA = srcA + dstM.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resM.b = (uMetal * srcA + dstM.b * dstM.a * (1.0 - srcA)) / outA;
                resM.a = outA;
            }
        }
    }
    outColor = resC;
    outMat = resM;
}
)";

constexpr const char* kExtraDab2dFrag = R"(#version 300 es
precision highp float;

uniform vec2 uCenterPx;
uniform float uRadiusPx;
uniform vec2 uRotCS;
uniform float uOpacity;
uniform float uHeightVal;
uniform vec3 uEmissive;
uniform int uErase;
uniform int uPaintHeight;
uniform int uPaintEmissive;
uniform int uUsePartMask;
uniform int uSmartMaskMode;
uniform float uSmartMaskStr;

uniform sampler2D uBrushTip;
uniform sampler2D uUvMask;
uniform sampler2D uScratchHeight;
uniform sampler2D uScratchEm;
uniform sampler2D uPartMask;
uniform sampler2D uAoCurv;

layout(location = 0) out vec4 outHeight;
layout(location = 1) out vec4 outEm;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    if (texelFetch(uUvMask, coord, 0).r < 0.5) discard;
    float partM = (uUsePartMask != 0) ? texelFetch(uPartMask, coord, 0).r : 1.0;
    if (partM < 0.02) discard;

    vec2 rel = (gl_FragCoord.xy - uCenterPx) / max(uRadiusPx, 1.0);
    float dNorm = length(rel);
    if (dNorm >= 1.05) discard;
    vec2 rotRel = vec2(rel.x * uRotCS.x - rel.y * uRotCS.y, rel.x * uRotCS.y + rel.y * uRotCS.x);
    vec2 tipUv = rotRel * 0.5 + 0.5;
    if (tipUv.x < 0.0 || tipUv.x > 1.0 || tipUv.y < 0.0 || tipUv.y > 1.0) discard;

    float smartM = 1.0;
    if (uSmartMaskMode == 1) {
        float ao = texelFetch(uAoCurv, coord, 0).r;
        float cav = (1.0 - ao) * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.10, 0.65, cav);
    } else if (uSmartMaskMode == 2) {
        float curv = texelFetch(uAoCurv, coord, 0).g;
        float ed = curv * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.12, 0.65, ed);
    }

    float tip = texture(uBrushTip, tipUv).r;
    float edgeAA = 1.0 - smoothstep(0.95, 1.02, dNorm);
    float srcA = tip * edgeAA * partM * smartM * uOpacity;
    if (srcA <= 0.002) discard;

    vec4 dstH = texelFetch(uScratchHeight, coord, 0);
    vec4 dstE = texelFetch(uScratchEm, coord, 0);
    vec4 resH = dstH;
    vec4 resE = dstE;

    if (uErase != 0) {
        float keep = 1.0 - srcA;
        if (uPaintHeight != 0) resH.a *= keep;
        if (uPaintEmissive != 0) resE.a *= keep;
    } else {
        if (uPaintHeight != 0) {
            float outA = srcA + dstH.a * (1.0 - srcA);
            if (outA > 1e-4) {
                float hv = (uHeightVal * srcA + dstH.r * dstH.a * (1.0 - srcA)) / outA;
                resH = vec4(hv, hv, hv, outA);
            }
        }
        if (uPaintEmissive != 0) {
            float outA = srcA + dstE.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resE.rgb = (uEmissive * srcA + dstE.rgb * dstE.a * (1.0 - srcA)) / outA;
                resE.a = outA;
            }
        }
    }
    outHeight = resH;
    outEm = resE;
}
)";

constexpr const char* kSmudgePickupFrag = R"(#version 300 es
precision highp float;

uniform sampler2D uSrcBase;
uniform sampler2D uSrcMR;
uniform ivec2 uSampleCoord;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outMat;

void main() {
    vec3 bc = texelFetch(uSrcBase, uSampleCoord, 0).rgb;
    vec2 mr = texelFetch(uSrcMR, uSampleCoord, 0).gb;
    outColor = vec4(bc, 1.0);
    outMat = vec4(1.0, mr.x, mr.y, 1.0);
}
)";

constexpr const char* kBlurFrag = R"(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vWorldNormal;

uniform vec3 uHitPos;
uniform vec3 uHitNormal;
uniform float uWorldRadius;
uniform float uStrength;
uniform float uStep;
uniform int uPaintColor;
uniform int uPaintRough;
uniform int uPaintMetal;

uniform sampler2D uBrushTip;
uniform sampler2D uScratchColor;
uniform sampler2D uScratchMat;
uniform sampler2D uCompBase;
uniform sampler2D uCompMR;
uniform sampler2D uUvMask;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outMat;

void main() {
    float nFade = smoothstep(-0.62, -0.18, dot(normalize(vWorldNormal), uHitNormal));
    if (nFade <= 0.002) discard;

    float dNorm = length(vWorldPos - uHitPos) / max(uWorldRadius, 1e-5);
    if (dNorm >= 1.02) discard;

    float tip = texture(uBrushTip, vec2(0.5 + clamp(dNorm, 0.0, 1.0) * 0.5, 0.5)).r;
    float aa = max(fwidth(dNorm), 0.015);
    float edgeAA = 1.0 - smoothstep(1.0 - aa, 1.0 + aa * 0.25, dNorm);
    float srcA = tip * edgeAA * nFade * uStrength;
    if (srcA <= 0.002) discard;

    ivec2 coord = ivec2(gl_FragCoord.xy);
    ivec2 sz = textureSize(uCompBase, 0);
    vec4 dstC = texelFetch(uScratchColor, coord, 0);
    vec4 dstM = texelFetch(uScratchMat, coord, 0);

    // 5x5 island-aware Gaussian blur reading the visible COMPOSITED surface
    // so sharp transitions on ANY layer (including Base) soften cleanly without gutter bleed
    float kw[5] = float[5](1.0, 4.0, 6.0, 4.0, 1.0);
    vec3 sumRgb = vec3(0.0);
    float sumRough = 0.0;
    float sumMetal = 0.0;
    float sumW = 0.0;

    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            float w = kw[dx + 2] * kw[dy + 2];
            ivec2 nc = clamp(coord + ivec2(int(round(float(dx) * uStep)), int(round(float(dy) * uStep))),
                             ivec2(0), sz - ivec2(1));
            float m = texelFetch(uUvMask, nc, 0).r;
            if (m < 0.5) continue;

            vec3 c = texelFetch(uCompBase, nc, 0).rgb;
            vec2 mr = texelFetch(uCompMR, nc, 0).gb;
            sumRgb += c * w;
            sumRough += mr.x * w;
            sumMetal += mr.y * w;
            sumW += w;
        }
    }

    vec4 resC = dstC;
    vec4 resM = dstM;

    if (sumW > 1e-4) {
        vec3 avgRgb = sumRgb / sumW;
        float avgRough = sumRough / sumW;
        float avgMetal = sumMetal / sumW;

        if (uPaintColor != 0) {
            float outA = srcA + dstC.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resC.rgb = (avgRgb * srcA + dstC.rgb * dstC.a * (1.0 - srcA)) / outA;
                resC.a = outA;
            }
        }
        if (uPaintRough != 0) {
            float outA = srcA + dstM.g * (1.0 - srcA);
            if (outA > 1e-4) {
                resM.r = (avgRough * srcA + dstM.r * dstM.g * (1.0 - srcA)) / outA;
                resM.g = outA;
            }
        }
        if (uPaintMetal != 0) {
            float outA = srcA + dstM.a * (1.0 - srcA);
            if (outA > 1e-4) {
                resM.b = (avgMetal * srcA + dstM.b * dstM.a * (1.0 - srcA)) / outA;
                resM.a = outA;
            }
        }
    }

    outColor = resC;
    outMat = resM;
}
)";

constexpr const char* kFillFrag = R"(#version 300 es
precision highp float;

uniform vec3 uColor;
uniform float uRough;
uniform float uMetal;
uniform float uOpacity;
uniform int uPaintColor;
uniform int uPaintRough;
uniform int uPaintMetal;
uniform int uUsePartMask;
uniform int uSmartMaskMode;
uniform float uSmartMaskStr;

uniform sampler2D uUvMask;
uniform sampler2D uScratchColor;
uniform sampler2D uScratchMat;
uniform sampler2D uPartMask;
uniform sampler2D uAoCurv;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outMat;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    float inside = texelFetch(uUvMask, coord, 0).r;
    vec4 dstC = texelFetch(uScratchColor, coord, 0);
    vec4 dstM = texelFetch(uScratchMat, coord, 0);

    float partM = (uUsePartMask != 0) ? texelFetch(uPartMask, coord, 0).r : 1.0;
    if (inside < 0.5 || partM < 0.02) {
        outColor = dstC;
        outMat = dstM;
        return;
    }

    float smartM = 1.0;
    if (uSmartMaskMode == 1) {
        float ao = texelFetch(uAoCurv, coord, 0).r;
        float cav = (1.0 - ao) * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.10, 0.65, cav);
    } else if (uSmartMaskMode == 2) {
        float curv = texelFetch(uAoCurv, coord, 0).g;
        float ed = curv * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.12, 0.65, ed);
    }

    float a = uOpacity * partM * smartM;
    vec4 resC = dstC;
    vec4 resM = dstM;

    if (uPaintColor != 0) {
        float outA = a + dstC.a * (1.0 - a);
        if (outA > 1e-4) {
            resC.rgb = (uColor * a + dstC.rgb * dstC.a * (1.0 - a)) / outA;
            resC.a = outA;
        }
    }
    if (uPaintRough != 0) {
        float outA = a + dstM.g * (1.0 - a);
        if (outA > 1e-4) {
            resM.r = (uRough * a + dstM.r * dstM.g * (1.0 - a)) / outA;
            resM.g = outA;
        }
    }
    if (uPaintMetal != 0) {
        float outA = a + dstM.a * (1.0 - a);
        if (outA > 1e-4) {
            resM.b = (uMetal * a + dstM.b * dstM.a * (1.0 - a)) / outA;
            resM.a = outA;
        }
    }

    outColor = resC;
    outMat = resM;
}
)";

constexpr const char* kExtraFillFrag = R"(#version 300 es
precision highp float;

uniform float uHeightVal;
uniform vec3 uEmissive;
uniform float uOpacity;
uniform int uPaintHeight;
uniform int uPaintEmissive;
uniform int uUsePartMask;
uniform int uSmartMaskMode;
uniform float uSmartMaskStr;

uniform sampler2D uUvMask;
uniform sampler2D uScratchHeight;
uniform sampler2D uScratchEm;
uniform sampler2D uPartMask;
uniform sampler2D uAoCurv;

layout(location = 0) out vec4 outHeight;
layout(location = 1) out vec4 outEm;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    float inside = texelFetch(uUvMask, coord, 0).r;
    vec4 dstH = texelFetch(uScratchHeight, coord, 0);
    vec4 dstE = texelFetch(uScratchEm, coord, 0);
    float partM = (uUsePartMask != 0) ? texelFetch(uPartMask, coord, 0).r : 1.0;

    if (inside < 0.5 || partM < 0.02) {
        outHeight = dstH;
        outEm = dstE;
        return;
    }

    float smartM = 1.0;
    if (uSmartMaskMode == 1) {
        float ao = texelFetch(uAoCurv, coord, 0).r;
        float cav = (1.0 - ao) * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.10, 0.65, cav);
    } else if (uSmartMaskMode == 2) {
        float curv = texelFetch(uAoCurv, coord, 0).g;
        float ed = curv * (0.5 + uSmartMaskStr * 2.0);
        smartM = smoothstep(0.12, 0.65, ed);
    }

    float a = uOpacity * partM * smartM;
    vec4 resH = dstH;
    vec4 resE = dstE;
    if (uPaintHeight != 0) {
        float outA = a + dstH.a * (1.0 - a);
        if (outA > 1e-4) {
            float hv = (uHeightVal * a + dstH.r * dstH.a * (1.0 - a)) / outA;
            resH = vec4(hv, hv, hv, outA);
        }
    }
    if (uPaintEmissive != 0) {
        float outA = a + dstE.a * (1.0 - a);
        if (outA > 1e-4) {
            resE.rgb = (uEmissive * a + dstE.rgb * dstE.a * (1.0 - a)) / outA;
            resE.a = outA;
        }
    }
    outHeight = resH;
    outEm = resE;
}
)";

constexpr const char* kCompositeFrag = R"(#version 300 es
precision highp float;

uniform sampler2D uLayerColor;
uniform sampler2D uLayerMat;
uniform sampler2D uScratchBase;
uniform sampler2D uScratchMR;
uniform float uLayerOpacity;
uniform int uBlendMode; // 0=Normal, 1=Multiply, 2=Overlay, 3=Screen, 4=Add

layout(location = 0) out vec4 outBase;
layout(location = 1) out vec4 outMR;

vec3 applyBlend(vec3 b, vec3 s, int mode) {
    if (mode == 1) return b * s;
    if (mode == 2) {
        vec3 lo = 2.0 * b * s;
        vec3 hi = 1.0 - 2.0 * (1.0 - b) * (1.0 - s);
        return mix(lo, hi, step(vec3(0.5), b));
    }
    if (mode == 3) return 1.0 - (1.0 - b) * (1.0 - s);
    if (mode == 4) return min(b + s, vec3(1.0));
    return s;
}

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    vec4 base = texelFetch(uScratchBase, coord, 0);
    vec4 mr = texelFetch(uScratchMR, coord, 0);
    vec4 lc = texelFetch(uLayerColor, coord, 0);
    vec4 lm = texelFetch(uLayerMat, coord, 0);

    float ca = lc.a * uLayerOpacity;
    vec3 blended = applyBlend(base.rgb, lc.rgb, uBlendMode);
    vec3 outRgb = mix(base.rgb, blended, ca);

    float ra = lm.g * uLayerOpacity;
    float outRough = mix(mr.g, lm.r, ra);

    float ma = lm.a * uLayerOpacity;
    float outMetal = mix(mr.b, lm.b, ma);

    outBase = vec4(outRgb, 1.0);
    outMR = vec4(1.0, outRough, outMetal, 1.0);
}
)";

constexpr const char* kHeightCompFrag = R"(#version 300 es
precision highp float;
uniform sampler2D uLayerH;
uniform sampler2D uScratchH;
uniform float uLayerOpacity;
layout(location = 0) out vec4 outH;
void main() {
    ivec2 c = ivec2(gl_FragCoord.xy);
    float base = texelFetch(uScratchH, c, 0).r;
    vec4 lh = texelFetch(uLayerH, c, 0);
    float a = lh.a * uLayerOpacity;
    float hv = clamp(base + (lh.r - 0.5) * a, 0.0, 1.0);
    outH = vec4(hv, hv, hv, 1.0);
}
)";

constexpr const char* kEmissiveCompFrag = R"(#version 300 es
precision highp float;
uniform sampler2D uLayerE;
uniform sampler2D uScratchE;
uniform float uLayerOpacity;
layout(location = 0) out vec4 outE;
void main() {
    ivec2 c = ivec2(gl_FragCoord.xy);
    vec3 base = texelFetch(uScratchE, c, 0).rgb;
    vec4 le = texelFetch(uLayerE, c, 0);
    float a = le.a * uLayerOpacity;
    outE = vec4(mix(base, le.rgb, a), 1.0);
}
)";

constexpr const char* kHeightToNormalFrag = R"(#version 300 es
precision highp float;
uniform sampler2D uHeightSrc;
uniform sampler2D uUvMask;
uniform sampler2D uBaseNormal;
uniform int uHasBaseNormal;
uniform float uStrength;
layout(location = 0) out vec4 outN;
float sampleH(ivec2 nc, float fallback) {
    return (texelFetch(uUvMask, nc, 0).r > 0.5) ? texelFetch(uHeightSrc, nc, 0).r : fallback;
}
vec2 sobelGrad(ivec2 c, ivec2 sz, int s, float hc) {
    float tl = sampleH(clamp(c + ivec2(-s, -s), ivec2(0), sz), hc);
    float t  = sampleH(clamp(c + ivec2( 0, -s), ivec2(0), sz), hc);
    float tr = sampleH(clamp(c + ivec2( s, -s), ivec2(0), sz), hc);
    float l  = sampleH(clamp(c + ivec2(-s,  0), ivec2(0), sz), hc);
    float r  = sampleH(clamp(c + ivec2( s,  0), ivec2(0), sz), hc);
    float bl = sampleH(clamp(c + ivec2(-s,  s), ivec2(0), sz), hc);
    float b  = sampleH(clamp(c + ivec2( 0,  s), ivec2(0), sz), hc);
    float br = sampleH(clamp(c + ivec2( s,  s), ivec2(0), sz), hc);
    return vec2((tr + 2.0 * r + br) - (tl + 2.0 * l + bl),
                (bl + 2.0 * b + br) - (tl + 2.0 * t + tr));
}
void main() {
    ivec2 c = ivec2(gl_FragCoord.xy);
    if (texelFetch(uUvMask, c, 0).r < 0.5) {
        outN = vec4(0.5, 0.5, 1.0, 1.0);
        return;
    }
    ivec2 sz = textureSize(uHeightSrc, 0) - ivec2(1);
    float hc = texelFetch(uHeightSrc, c, 0).r;
    vec2 g = sobelGrad(c, sz, 1, hc) * 0.75 +
             sobelGrad(c, sz, 2, hc) * 0.25;
    vec3 n = normalize(vec3(-g.x * uStrength, -g.y * uStrength, 1.0));
    if (uHasBaseNormal != 0) {
        vec3 nB = texelFetch(uBaseNormal, c, 0).rgb * 2.0 - 1.0;
        float lenB = length(nB);
        nB = (lenB > 1e-4) ? (nB / lenB) : vec3(0.0, 0.0, 1.0);
        vec3 t = nB + vec3(0.0, 0.0, 1.0);
        vec3 u = n * vec3(-1.0, -1.0, 1.0);
        n = normalize(t * dot(t, u) - u * t.z);
    }
    outN = vec4(n * 0.5 + 0.5, 1.0);
}
)";

constexpr const char* kDilateSingleFrag = R"(#version 300 es
precision highp float;

uniform sampler2D uSrcTex;
uniform sampler2D uSrcMask;

layout(location = 0) out vec4 outColor;
layout(location = 1) out vec4 outMask;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    float m = texelFetch(uSrcMask, coord, 0).r;
    if (m > 0.5) {
        outColor = texelFetch(uSrcTex, coord, 0);
        outMask = vec4(1.0);
        return;
    }

    ivec2 sz = textureSize(uSrcTex, 0);
    vec4 sumCol = vec4(0.0);
    float count = 0.0;

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            ivec2 nc = clamp(coord + ivec2(dx, dy), ivec2(0), sz - ivec2(1));
            if (texelFetch(uSrcMask, nc, 0).r > 0.5) {
                sumCol += texelFetch(uSrcTex, nc, 0);
                count += 1.0;
            }
        }
    }

    if (count > 0.0) {
        outColor = sumCol / count;
        outMask = vec4(1.0);
    } else {
        outColor = texelFetch(uSrcTex, coord, 0);
        outMask = vec4(0.0);
    }
}
)";

constexpr const char* kBakeRasterVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aUv;
layout(location = 1) in vec2 aAoCurv;
out vec2 vAoCurv;
void main() {
    vAoCurv = aAoCurv;
    gl_Position = vec4(aUv.x * 2.0 - 1.0, aUv.y * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* kBakeRasterFrag = R"(#version 300 es
precision highp float;
in vec2 vAoCurv;
layout(location = 0) out vec4 outAoCurv;
void main() {
    outAoCurv = vec4(vAoCurv.x, vAoCurv.y, 0.0, 1.0);
}
)";

constexpr const char* kDilateFrag = R"(#version 300 es
precision highp float;

uniform sampler2D uSrcBase;
uniform sampler2D uSrcMR;
uniform sampler2D uSrcMask;

layout(location = 0) out vec4 outBase;
layout(location = 1) out vec4 outMR;
layout(location = 2) out vec4 outMask;

void main() {
    ivec2 coord = ivec2(gl_FragCoord.xy);
    float m = texelFetch(uSrcMask, coord, 0).r;
    if (m > 0.5) {
        outBase = texelFetch(uSrcBase, coord, 0);
        outMR = texelFetch(uSrcMR, coord, 0);
        outMask = vec4(1.0);
        return;
    }

    ivec2 sz = textureSize(uSrcBase, 0);
    vec3 sumRgb = vec3(0.0);
    vec4 sumMR = vec4(0.0);
    float count = 0.0;

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            if (dx == 0 && dy == 0) continue;
            ivec2 nc = clamp(coord + ivec2(dx, dy), ivec2(0), sz - ivec2(1));
            if (texelFetch(uSrcMask, nc, 0).r > 0.5) {
                sumRgb += texelFetch(uSrcBase, nc, 0).rgb;
                sumMR += texelFetch(uSrcMR, nc, 0);
                count += 1.0;
            }
        }
    }

    if (count > 0.0) {
        outBase = vec4(sumRgb / count, 1.0);
        outMR = sumMR / count;
        outMask = vec4(1.0);
    } else {
        outBase = texelFetch(uSrcBase, coord, 0);
        outMR = texelFetch(uSrcMR, coord, 0);
        outMask = vec4(0.0);
    }
}
)";

inline float smoothstepf(float e0, float e1, float x) {
    float t = clampf((x - e0) / std::max(e1 - e0, 1e-5f), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

GLuint GpuPaintPipeline::compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        LOGE("Shader compile error: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint GpuPaintPipeline::linkProgram(const char* vs, const char* fs) {
    GLuint v = compileShader(GL_VERTEX_SHADER, vs);
    GLuint f = compileShader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f) {
        if (v) glDeleteShader(v);
        if (f) glDeleteShader(f);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        LOGE("Program link error: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

GLuint GpuPaintPipeline::createRgba8Tex(int w, int h, const void* data, bool mipmaps) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (mipmaps) {
        // Optional 4x anisotropic filtering for crisp grazing-angle 3D edges
        constexpr GLenum kMaxAniso = 0x84FE;
        glTexParameterf(GL_TEXTURE_2D, kMaxAniso, 4.0f);
        // Clear GL_INVALID_ENUM gracefully if extension isn't present
        glGetError();
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    if (mipmaps) {
        glGenerateMipmap(GL_TEXTURE_2D);
    }
    return tex;
}

GLuint GpuPaintPipeline::createR8Tex(int w, int h) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    return tex;
}

bool GpuPaintPipeline::init() {
    destroy();

    dabProgram_ = linkProgram(kDabVert, kDabFrag);
    extraDabProgram_ = linkProgram(kDabVert, kExtraDabFrag);
    dab2dProgram_ = linkProgram(kFullscreenVert, kDab2dFrag);
    extraDab2dProgram_ = linkProgram(kFullscreenVert, kExtraDab2dFrag);
    maskProgram_ = linkProgram(kDabVert, kMaskFrag);
    blurProgram_ = linkProgram(kDabVert, kBlurFrag);
    fillProgram_ = linkProgram(kFullscreenVert, kFillFrag);
    extraFillProgram_ = linkProgram(kFullscreenVert, kExtraFillFrag);
    compositeProgram_ = linkProgram(kFullscreenVert, kCompositeFrag);
    heightCompProgram_ = linkProgram(kFullscreenVert, kHeightCompFrag);
    emissiveCompProgram_ = linkProgram(kFullscreenVert, kEmissiveCompFrag);
    heightToNormalProgram_ = linkProgram(kFullscreenVert, kHeightToNormalFrag);
    dilateProgram_ = linkProgram(kFullscreenVert, kDilateFrag);
    dilateSingleProgram_ = linkProgram(kFullscreenVert, kDilateSingleFrag);
    bakeRasterProgram_ = linkProgram(kBakeRasterVert, kBakeRasterFrag);
    smudgePickupProgram_ = linkProgram(kFullscreenVert, kSmudgePickupFrag);
    if (!dabProgram_ || !extraDabProgram_ || !dab2dProgram_ || !extraDab2dProgram_ || !maskProgram_ || !blurProgram_ || !fillProgram_ ||
        !extraFillProgram_ || !compositeProgram_ || !heightCompProgram_ || !emissiveCompProgram_ ||
        !heightToNormalProgram_ || !dilateProgram_ || !dilateSingleProgram_ || !bakeRasterProgram_ || !smudgePickupProgram_) {
        destroy();
        return false;
    }

    uDabHitPos_ = glGetUniformLocation(dabProgram_, "uHitPos");
    uDabHitNormal_ = glGetUniformLocation(dabProgram_, "uHitNormal");
    uDabTangent_ = glGetUniformLocation(dabProgram_, "uTangent");
    uDabBitangent_ = glGetUniformLocation(dabProgram_, "uBitangent");
    uDabWorldRadius_ = glGetUniformLocation(dabProgram_, "uWorldRadius");
    uDabOpacity_ = glGetUniformLocation(dabProgram_, "uOpacity");
    uDabColor_ = glGetUniformLocation(dabProgram_, "uColor");
    uDabRough_ = glGetUniformLocation(dabProgram_, "uRough");
    uDabMetal_ = glGetUniformLocation(dabProgram_, "uMetal");
    uDabErase_ = glGetUniformLocation(dabProgram_, "uErase");
    uDabPaintColor_ = glGetUniformLocation(dabProgram_, "uPaintColor");
    uDabPaintRough_ = glGetUniformLocation(dabProgram_, "uPaintRough");
    uDabPaintMetal_ = glGetUniformLocation(dabProgram_, "uPaintMetal");
    uDabUsePickup_ = glGetUniformLocation(dabProgram_, "uUsePickup");
    uDabUsePartMask_ = glGetUniformLocation(dabProgram_, "uUsePartMask");
    uDabSmartMaskMode_ = glGetUniformLocation(dabProgram_, "uSmartMaskMode");
    uDabSmartMaskStr_ = glGetUniformLocation(dabProgram_, "uSmartMaskStr");
    uDabTip_ = glGetUniformLocation(dabProgram_, "uBrushTip");
    uDabScratchColor_ = glGetUniformLocation(dabProgram_, "uScratchColor");
    uDabScratchMat_ = glGetUniformLocation(dabProgram_, "uScratchMat");
    uDabPickupColor_ = glGetUniformLocation(dabProgram_, "uPickupColor");
    uDabPickupMat_ = glGetUniformLocation(dabProgram_, "uPickupMat");
    uDabPartMask_ = glGetUniformLocation(dabProgram_, "uPartMask");
    uDabAoCurv_ = glGetUniformLocation(dabProgram_, "uAoCurv");

    uEDabHitPos_ = glGetUniformLocation(extraDabProgram_, "uHitPos");
    uEDabHitNormal_ = glGetUniformLocation(extraDabProgram_, "uHitNormal");
    uEDabTangent_ = glGetUniformLocation(extraDabProgram_, "uTangent");
    uEDabBitangent_ = glGetUniformLocation(extraDabProgram_, "uBitangent");
    uEDabWorldRadius_ = glGetUniformLocation(extraDabProgram_, "uWorldRadius");
    uEDabOpacity_ = glGetUniformLocation(extraDabProgram_, "uOpacity");
    uEDabHeight_ = glGetUniformLocation(extraDabProgram_, "uHeightVal");
    uEDabEmissive_ = glGetUniformLocation(extraDabProgram_, "uEmissive");
    uEDabErase_ = glGetUniformLocation(extraDabProgram_, "uErase");
    uEDabPaintHeight_ = glGetUniformLocation(extraDabProgram_, "uPaintHeight");
    uEDabPaintEmissive_ = glGetUniformLocation(extraDabProgram_, "uPaintEmissive");
    uEDabUsePartMask_ = glGetUniformLocation(extraDabProgram_, "uUsePartMask");
    uEDabSmartMaskMode_ = glGetUniformLocation(extraDabProgram_, "uSmartMaskMode");
    uEDabSmartMaskStr_ = glGetUniformLocation(extraDabProgram_, "uSmartMaskStr");
    uEDabTip_ = glGetUniformLocation(extraDabProgram_, "uBrushTip");
    uEDabScratchHeight_ = glGetUniformLocation(extraDabProgram_, "uScratchHeight");
    uEDabScratchEm_ = glGetUniformLocation(extraDabProgram_, "uScratchEm");
    uEDabPartMask_ = glGetUniformLocation(extraDabProgram_, "uPartMask");
    uEDabAoCurv_ = glGetUniformLocation(extraDabProgram_, "uAoCurv");

    uD2Center_ = glGetUniformLocation(dab2dProgram_, "uCenterPx");
    uD2Radius_ = glGetUniformLocation(dab2dProgram_, "uRadiusPx");
    uD2RotCS_ = glGetUniformLocation(dab2dProgram_, "uRotCS");
    uD2Opacity_ = glGetUniformLocation(dab2dProgram_, "uOpacity");
    uD2Color_ = glGetUniformLocation(dab2dProgram_, "uColor");
    uD2Rough_ = glGetUniformLocation(dab2dProgram_, "uRough");
    uD2Metal_ = glGetUniformLocation(dab2dProgram_, "uMetal");
    uD2Erase_ = glGetUniformLocation(dab2dProgram_, "uErase");
    uD2PaintColor_ = glGetUniformLocation(dab2dProgram_, "uPaintColor");
    uD2PaintRough_ = glGetUniformLocation(dab2dProgram_, "uPaintRough");
    uD2PaintMetal_ = glGetUniformLocation(dab2dProgram_, "uPaintMetal");
    uD2UsePartMask_ = glGetUniformLocation(dab2dProgram_, "uUsePartMask");
    uD2SmartMaskMode_ = glGetUniformLocation(dab2dProgram_, "uSmartMaskMode");
    uD2SmartMaskStr_ = glGetUniformLocation(dab2dProgram_, "uSmartMaskStr");
    uD2Tip_ = glGetUniformLocation(dab2dProgram_, "uBrushTip");
    uD2UvMask_ = glGetUniformLocation(dab2dProgram_, "uUvMask");
    uD2ScratchColor_ = glGetUniformLocation(dab2dProgram_, "uScratchColor");
    uD2ScratchMat_ = glGetUniformLocation(dab2dProgram_, "uScratchMat");
    uD2PartMask_ = glGetUniformLocation(dab2dProgram_, "uPartMask");
    uD2AoCurv_ = glGetUniformLocation(dab2dProgram_, "uAoCurv");

    uED2Center_ = glGetUniformLocation(extraDab2dProgram_, "uCenterPx");
    uED2Radius_ = glGetUniformLocation(extraDab2dProgram_, "uRadiusPx");
    uED2RotCS_ = glGetUniformLocation(extraDab2dProgram_, "uRotCS");
    uED2Opacity_ = glGetUniformLocation(extraDab2dProgram_, "uOpacity");
    uED2Height_ = glGetUniformLocation(extraDab2dProgram_, "uHeightVal");
    uED2Emissive_ = glGetUniformLocation(extraDab2dProgram_, "uEmissive");
    uED2Erase_ = glGetUniformLocation(extraDab2dProgram_, "uErase");
    uED2PaintHeight_ = glGetUniformLocation(extraDab2dProgram_, "uPaintHeight");
    uED2PaintEmissive_ = glGetUniformLocation(extraDab2dProgram_, "uPaintEmissive");
    uED2UsePartMask_ = glGetUniformLocation(extraDab2dProgram_, "uUsePartMask");
    uED2SmartMaskMode_ = glGetUniformLocation(extraDab2dProgram_, "uSmartMaskMode");
    uED2SmartMaskStr_ = glGetUniformLocation(extraDab2dProgram_, "uSmartMaskStr");
    uED2Tip_ = glGetUniformLocation(extraDab2dProgram_, "uBrushTip");
    uED2UvMask_ = glGetUniformLocation(extraDab2dProgram_, "uUvMask");
    uED2ScratchHeight_ = glGetUniformLocation(extraDab2dProgram_, "uScratchHeight");
    uED2ScratchEm_ = glGetUniformLocation(extraDab2dProgram_, "uScratchEm");
    uED2PartMask_ = glGetUniformLocation(extraDab2dProgram_, "uPartMask");
    uED2AoCurv_ = glGetUniformLocation(extraDab2dProgram_, "uAoCurv");

    uBlurHitPos_ = glGetUniformLocation(blurProgram_, "uHitPos");
    uBlurHitNormal_ = glGetUniformLocation(blurProgram_, "uHitNormal");
    uBlurWorldRadius_ = glGetUniformLocation(blurProgram_, "uWorldRadius");
    uBlurStrength_ = glGetUniformLocation(blurProgram_, "uStrength");
    uBlurStep_ = glGetUniformLocation(blurProgram_, "uStep");
    uBlurPaintColor_ = glGetUniformLocation(blurProgram_, "uPaintColor");
    uBlurPaintRough_ = glGetUniformLocation(blurProgram_, "uPaintRough");
    uBlurPaintMetal_ = glGetUniformLocation(blurProgram_, "uPaintMetal");
    uBlurTip_ = glGetUniformLocation(blurProgram_, "uBrushTip");
    uBlurScratchColor_ = glGetUniformLocation(blurProgram_, "uScratchColor");
    uBlurScratchMat_ = glGetUniformLocation(blurProgram_, "uScratchMat");
    uBlurCompBase_ = glGetUniformLocation(blurProgram_, "uCompBase");
    uBlurCompMR_ = glGetUniformLocation(blurProgram_, "uCompMR");
    uBlurUvMask_ = glGetUniformLocation(blurProgram_, "uUvMask");

    uFillColor_ = glGetUniformLocation(fillProgram_, "uColor");
    uFillRough_ = glGetUniformLocation(fillProgram_, "uRough");
    uFillMetal_ = glGetUniformLocation(fillProgram_, "uMetal");
    uFillOpacity_ = glGetUniformLocation(fillProgram_, "uOpacity");
    uFillPaintColor_ = glGetUniformLocation(fillProgram_, "uPaintColor");
    uFillPaintRough_ = glGetUniformLocation(fillProgram_, "uPaintRough");
    uFillPaintMetal_ = glGetUniformLocation(fillProgram_, "uPaintMetal");
    uFillUsePartMask_ = glGetUniformLocation(fillProgram_, "uUsePartMask");
    uFillSmartMaskMode_ = glGetUniformLocation(fillProgram_, "uSmartMaskMode");
    uFillSmartMaskStr_ = glGetUniformLocation(fillProgram_, "uSmartMaskStr");
    uFillUvMask_ = glGetUniformLocation(fillProgram_, "uUvMask");
    uFillScratchColor_ = glGetUniformLocation(fillProgram_, "uScratchColor");
    uFillScratchMat_ = glGetUniformLocation(fillProgram_, "uScratchMat");
    uFillPartMask_ = glGetUniformLocation(fillProgram_, "uPartMask");
    uFillAoCurv_ = glGetUniformLocation(fillProgram_, "uAoCurv");

    uEFillHeight_ = glGetUniformLocation(extraFillProgram_, "uHeightVal");
    uEFillEmissive_ = glGetUniformLocation(extraFillProgram_, "uEmissive");
    uEFillOpacity_ = glGetUniformLocation(extraFillProgram_, "uOpacity");
    uEFillPaintHeight_ = glGetUniformLocation(extraFillProgram_, "uPaintHeight");
    uEFillPaintEmissive_ = glGetUniformLocation(extraFillProgram_, "uPaintEmissive");
    uEFillUsePartMask_ = glGetUniformLocation(extraFillProgram_, "uUsePartMask");
    uEFillSmartMaskMode_ = glGetUniformLocation(extraFillProgram_, "uSmartMaskMode");
    uEFillSmartMaskStr_ = glGetUniformLocation(extraFillProgram_, "uSmartMaskStr");
    uEFillUvMask_ = glGetUniformLocation(extraFillProgram_, "uUvMask");
    uEFillScratchHeight_ = glGetUniformLocation(extraFillProgram_, "uScratchHeight");
    uEFillScratchEm_ = glGetUniformLocation(extraFillProgram_, "uScratchEm");
    uEFillPartMask_ = glGetUniformLocation(extraFillProgram_, "uPartMask");
    uEFillAoCurv_ = glGetUniformLocation(extraFillProgram_, "uAoCurv");

    uCompLayerColor_ = glGetUniformLocation(compositeProgram_, "uLayerColor");
    uCompLayerMat_ = glGetUniformLocation(compositeProgram_, "uLayerMat");
    uCompScratchBase_ = glGetUniformLocation(compositeProgram_, "uScratchBase");
    uCompScratchMR_ = glGetUniformLocation(compositeProgram_, "uScratchMR");
    uCompOpacity_ = glGetUniformLocation(compositeProgram_, "uLayerOpacity");
    uCompBlendMode_ = glGetUniformLocation(compositeProgram_, "uBlendMode");

    uHCompLayer_ = glGetUniformLocation(heightCompProgram_, "uLayerH");
    uHCompScratch_ = glGetUniformLocation(heightCompProgram_, "uScratchH");
    uHCompOpacity_ = glGetUniformLocation(heightCompProgram_, "uLayerOpacity");
    uECompLayer_ = glGetUniformLocation(emissiveCompProgram_, "uLayerE");
    uECompScratch_ = glGetUniformLocation(emissiveCompProgram_, "uScratchE");
    uECompOpacity_ = glGetUniformLocation(emissiveCompProgram_, "uLayerOpacity");
    uH2NSrc_ = glGetUniformLocation(heightToNormalProgram_, "uHeightSrc");
    uH2NStrength_ = glGetUniformLocation(heightToNormalProgram_, "uStrength");
    uH2NUvMask_ = glGetUniformLocation(heightToNormalProgram_, "uUvMask");
    uH2NBaseNormal_ = glGetUniformLocation(heightToNormalProgram_, "uBaseNormal");
    uH2NHasBaseNormal_ = glGetUniformLocation(heightToNormalProgram_, "uHasBaseNormal");

    uDilSrcBase_ = glGetUniformLocation(dilateProgram_, "uSrcBase");
    uDilSrcMR_ = glGetUniformLocation(dilateProgram_, "uSrcMR");
    uDilSrcMask_ = glGetUniformLocation(dilateProgram_, "uSrcMask");
    uDil1SrcTex_ = glGetUniformLocation(dilateSingleProgram_, "uSrcTex");
    uDil1SrcMask_ = glGetUniformLocation(dilateSingleProgram_, "uSrcMask");

    uSmudgeSrcBase_ = glGetUniformLocation(smudgePickupProgram_, "uSrcBase");
    uSmudgeSrcMR_ = glGetUniformLocation(smudgePickupProgram_, "uSrcMR");
    uSmudgeSampleCoord_ = glGetUniformLocation(smudgePickupProgram_, "uSampleCoord");

    glGenVertexArrays(1, &emptyVao_);
    glGenVertexArrays(1, &dabVao_);
    glGenBuffers(1, &dabIbo_);
    boundMeshVbo_ = 0;
    glGenFramebuffers(1, &fboWork_);
    glGenFramebuffers(1, &fboRead_);

    smudgePickupColorTex_ = createRgba8Tex(1, 1, nullptr, false);
    smudgePickupMatTex_ = createRgba8Tex(1, 1, nullptr, false);
    uint8_t whitePx[4] = {255, 255, 255, 255};
    defaultWhiteTex_ = createRgba8Tex(1, 1, whitePx, false);

    GLint maxSz = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSz);
    maxTexSize_ = (maxSz >= 1024) ? maxSz : 2048;
    LOGE("GPU Paint init OK: GL_MAX_TEXTURE_SIZE=%d", maxTexSize_);

    glGenTextures(1, &brushTipTex_);
    glBindTexture(GL_TEXTURE_2D, brushTipTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    updateBrushTip(0, 0.65f);

    ready_ = true;
    return true;
}

void GpuPaintPipeline::detachFboAttachments() {
    if (fboWork_) {
        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    }
    if (fboRead_) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fboRead_);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool GpuPaintPipeline::checkFboStatus(const char* tag) {
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        LOGE("FBO incomplete at %s: 0x%x (size=%dx%d)", tag, static_cast<unsigned>(status), width_, height_);
        return false;
    }
    return true;
}

void GpuPaintPipeline::logGlError(const char* tag) {
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        LOGE("GL error at %s: 0x%x (size=%dx%d)", tag, static_cast<unsigned>(err), width_, height_);
    }
}

void GpuPaintPipeline::releaseCanvasResources() {
    detachFboAttachments();
    for (auto& l : layers_) {
        if (l.texColor) glDeleteTextures(1, &l.texColor);
        if (l.texMat) glDeleteTextures(1, &l.texMat);
        if (l.texHeight) glDeleteTextures(1, &l.texHeight);
        if (l.texEmissive) glDeleteTextures(1, &l.texEmissive);
    }
    layers_.clear();
    undoStack_.clear();
    redoStack_.clear();
    strokeActive_ = false;
    strokeDirtyRect_.clear();
    partMaskActive_ = false;
    hasBakedAoCurv_ = false;

    auto del = [](GLuint& t) { if (t) { glDeleteTextures(1, &t); t = 0; } };
    del(scratchColorTex_);
    del(scratchMatTex_);
    del(compBaseColorTex_);
    del(compMetalRoughTex_);
    del(displayBaseColorTex_);
    del(displayMetalRoughTex_);
    del(backupColorTex_);
    del(backupMatTex_);
    del(compHeightTex_);
    del(scratchHeightTex_);
    del(displayNormalTex_);
    del(backupHeightTex_);
    del(baseNormalTex_);
    del(compEmissiveTex_);
    del(scratchEmissiveTex_);
    del(displayEmissiveTex_);
    del(backupEmissiveTex_);
    del(uvMaskTex_);
    del(partMaskTex_);
    del(bakedAoCurvTex_);
    del(dilMaskA_);
    del(dilMaskB_);
    width_ = 0;
    height_ = 0;
}

void GpuPaintPipeline::destroy() {
    releaseCanvasResources();
    auto delP = [](GLuint& p) { if (p) { glDeleteProgram(p); p = 0; } };
    delP(dabProgram_);
    delP(extraDabProgram_);
    delP(dab2dProgram_);
    delP(extraDab2dProgram_);
    delP(maskProgram_);
    delP(blurProgram_);
    delP(fillProgram_);
    delP(extraFillProgram_);
    delP(compositeProgram_);
    delP(heightCompProgram_);
    delP(emissiveCompProgram_);
    delP(heightToNormalProgram_);
    delP(dilateProgram_);
    delP(dilateSingleProgram_);
    delP(bakeRasterProgram_);
    delP(smudgePickupProgram_);
    if (emptyVao_) { glDeleteVertexArrays(1, &emptyVao_); emptyVao_ = 0; }
    if (dabVao_) { glDeleteVertexArrays(1, &dabVao_); dabVao_ = 0; }
    if (dabIbo_) { glDeleteBuffers(1, &dabIbo_); dabIbo_ = 0; }
    boundMeshVbo_ = 0;
    if (smudgePickupColorTex_) { glDeleteTextures(1, &smudgePickupColorTex_); smudgePickupColorTex_ = 0; }
    if (smudgePickupMatTex_) { glDeleteTextures(1, &smudgePickupMatTex_); smudgePickupMatTex_ = 0; }
    if (defaultWhiteTex_) { glDeleteTextures(1, &defaultWhiteTex_); defaultWhiteTex_ = 0; }
    if (fboWork_) { glDeleteFramebuffers(1, &fboWork_); fboWork_ = 0; }
    if (fboRead_) { glDeleteFramebuffers(1, &fboRead_); fboRead_ = 0; }
    if (brushTipTex_) { glDeleteTextures(1, &brushTipTex_); brushTipTex_ = 0; }
    cachedTipHardness_ = -1.0f;
    cachedTipKind_ = -1;
    displayMipmapsValid_ = false;
    displayUsingMipmaps_ = true;
    ready_ = false;
}

void GpuPaintPipeline::updateBrushTip(int tipKind, float hardness) {
    float h = clampf(hardness, 0.0f, 0.98f);
    int tk = std::clamp(tipKind, 0, 5);
    if (tk == cachedTipKind_ && std::fabs(h - cachedTipHardness_) < 0.01f) return;
    cachedTipKind_ = tk;
    cachedTipHardness_ = h;

    auto hash2 = [](int x, int y) -> float {
        uint32_t n = static_cast<uint32_t>(x * 374761393 + y * 668265263);
        n = (n ^ (n >> 13)) * 1274126177u;
        return static_cast<float>((n ^ (n >> 16)) & 0xFFFFu) / 65535.0f;
    };
    auto vnoise = [&](float fx, float fy) -> float {
        int ix = static_cast<int>(std::floor(fx));
        int iy = static_cast<int>(std::floor(fy));
        float tx = fx - ix, ty = fy - iy;
        tx = tx * tx * (3.0f - 2.0f * tx);
        ty = ty * ty * (3.0f - 2.0f * ty);
        float a = hash2(ix, iy), b = hash2(ix + 1, iy);
        float c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
        return (a * (1.0f - tx) + b * tx) * (1.0f - ty) + (c * (1.0f - tx) + d * tx) * ty;
    };

    std::vector<uint8_t> data(kTipSize * kTipSize);
    for (int y = 0; y < kTipSize; ++y) {
        float dy = (y + 0.5f) / static_cast<float>(kTipSize) * 2.0f - 1.0f;
        for (int x = 0; x < kTipSize; ++x) {
            float dx = (x + 0.5f) / static_cast<float>(kTipSize) * 2.0f - 1.0f;
            float r = std::sqrt(dx * dx + dy * dy);
            float base = 1.0f - smoothstepf(h, 1.0f, r);
            float val = base;
            if (tk == 1) { // Square
                float sq = std::max(std::fabs(dx), std::fabs(dy));
                val = 1.0f - smoothstepf(h * 0.88f, 0.96f, sq);
            } else if (tk == 2) { // Grunge
                float n = vnoise(dx * 6.0f + 12.0f, dy * 6.0f + 7.0f) * 0.6f +
                          vnoise(dx * 15.0f + 3.0f, dy * 15.0f + 19.0f) * 0.4f;
                val = base * smoothstepf(0.28f, 0.72f, n);
            } else if (tk == 3) { // Scratches
                float s1 = std::fabs(dy + dx * 0.15f);
                float s2 = std::fabs(dy - 0.30f - dx * 0.08f);
                float s3 = std::fabs(dy + 0.32f + dx * 0.10f);
                float lines = std::max({
                    1.0f - smoothstepf(0.02f, 0.07f, s1),
                    1.0f - smoothstepf(0.015f, 0.055f, s2),
                    1.0f - smoothstepf(0.015f, 0.055f, s3)
                });
                val = base * lines;
            } else if (tk == 4) { // Speckle / Spatter
                float n = hash2(x / 3, y / 3);
                float n2 = vnoise(dx * 9.0f + 21.0f, dy * 9.0f + 11.0f);
                val = base * ((n * n2 > 0.34f) ? 1.0f : 0.0f);
            } else if (tk == 5) { // Pores / Stipple
                float n = vnoise(dx * 14.0f + 5.0f, dy * 14.0f + 9.0f);
                val = base * smoothstepf(0.56f, 0.80f, n);
            }
            data[static_cast<size_t>(y) * kTipSize + x] = static_cast<uint8_t>(clampf(val * 255.0f, 0.0f, 255.0f));
        }
    }
    glBindTexture(GL_TEXTURE_2D, brushTipTex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kTipSize, kTipSize, 0, GL_RED, GL_UNSIGNED_BYTE, data.data());
}

void GpuPaintPipeline::computeStampFrame(const Vec3& normal, float angle, Vec3& outT, Vec3& outB) const {
    Vec3 n = normalize(normal);
    Vec3 ref = (std::fabs(n.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
    Vec3 t0 = normalize(cross(ref, n));
    Vec3 b0 = normalize(cross(n, t0));
    float c = std::cos(angle);
    float s = std::sin(angle);
    outT = t0 * c + b0 * s;
    outB = b0 * c - t0 * s;
}

bool GpuPaintPipeline::hasAnyHeightLayer() const {
    if (!compHeightTex_ || !displayNormalTex_) return false;
    for (const auto& l : layers_) if (l.texHeight) return true;
    return false;
}

bool GpuPaintPipeline::hasAnyEmissiveLayer() const {
    if (!compEmissiveTex_ || !displayEmissiveTex_) return false;
    for (const auto& l : layers_) if (l.texEmissive) return true;
    return false;
}

void GpuPaintPipeline::ensureHeightResources() {
    if (compHeightTex_ || width_ <= 0 || height_ <= 0) return;
    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    std::vector<uint8_t> neutral(pxCount * 4u, 128u);
    for (size_t i = 0; i < pxCount; ++i) neutral[i * 4u + 3u] = 255u;
    std::vector<uint8_t> flatN(pxCount * 4u);
    for (size_t i = 0; i < pxCount; ++i) {
        flatN[i * 4u + 0u] = 128u; flatN[i * 4u + 1u] = 128u; flatN[i * 4u + 2u] = 255u; flatN[i * 4u + 3u] = 255u;
    }
    compHeightTex_ = createRgba8Tex(width_, height_, neutral.data(), false);
    scratchHeightTex_ = createRgba8Tex(width_, height_, neutral.data(), false);
    backupHeightTex_ = createRgba8Tex(width_, height_, neutral.data(), false);
    displayNormalTex_ = createRgba8Tex(width_, height_, flatN.data(), false);
}

void GpuPaintPipeline::ensureEmissiveResources() {
    if (compEmissiveTex_ || width_ <= 0 || height_ <= 0) return;
    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    std::vector<uint8_t> black(pxCount * 4u, 0u);
    for (size_t i = 0; i < pxCount; ++i) black[i * 4u + 3u] = 255u;
    compEmissiveTex_ = createRgba8Tex(width_, height_, black.data(), false);
    scratchEmissiveTex_ = createRgba8Tex(width_, height_, black.data(), false);
    backupEmissiveTex_ = createRgba8Tex(width_, height_, black.data(), false);
    displayEmissiveTex_ = createRgba8Tex(width_, height_, black.data(), false);
}

void GpuPaintPipeline::ensureLayerHeightTex(GpuLayer& layer) {
    ensureHeightResources();
    if (layer.texHeight) return;
    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    std::vector<uint8_t> empty(pxCount * 4u, 0u);
    for (size_t i = 0; i < pxCount; ++i) {
        empty[i * 4u + 0u] = 128u;
        empty[i * 4u + 1u] = 128u;
        empty[i * 4u + 2u] = 128u;
        empty[i * 4u + 3u] = 0u;
    }
    layer.texHeight = createRgba8Tex(width_, height_, empty.data(), false);
}

void GpuPaintPipeline::ensureLayerEmissiveTex(GpuLayer& layer) {
    ensureEmissiveResources();
    if (layer.texEmissive) return;
    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);
    std::vector<uint8_t> empty(pxCount * 4u, 0u);
    layer.texEmissive = createRgba8Tex(width_, height_, empty.data(), false);
}

bool GpuPaintPipeline::syncFromDocument(const PaintDocument& doc, bool runComposite) {
    if (!ready_) return false;
    releaseCanvasResources();

    width_ = std::min(doc.width(), maxTexSize_);
    height_ = std::min(doc.height(), maxTexSize_);
    if (width_ <= 0 || height_ <= 0) return false;

    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);

    scratchColorTex_ = createRgba8Tex(width_, height_);
    scratchMatTex_ = createRgba8Tex(width_, height_);
    compBaseColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    compMetalRoughTex_ = createRgba8Tex(width_, height_, nullptr, false);
    displayBaseColorTex_ = createRgba8Tex(width_, height_, nullptr, true);
    displayMetalRoughTex_ = createRgba8Tex(width_, height_, nullptr, true);
    backupColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    backupMatTex_ = createRgba8Tex(width_, height_, nullptr, false);
    uvMaskTex_ = createR8Tex(width_, height_);
    dilMaskA_ = createR8Tex(width_, height_);
    dilMaskB_ = createR8Tex(width_, height_);

    // Upload layers from CPU document
    const auto& srcLayers = doc.layers();
    std::vector<uint8_t> packedMat(pxCount * 4u);
    nextLayerId_ = 1;
    for (const auto& sl : srcLayers) {
        GpuLayer gl;
        gl.id = sl.id;
        gl.name = sl.name;
        gl.visible = sl.visible;
        gl.opacity = sl.opacity;
        nextLayerId_ = std::max(nextLayerId_, sl.id + 1u);

        gl.texColor = createRgba8Tex(width_, height_, sl.baseColor.data());
        for (size_t i = 0; i < pxCount; ++i) {
            packedMat[i * 4u + 0u] = sl.roughness[i * 2u + 0u];
            packedMat[i * 4u + 1u] = sl.roughness[i * 2u + 1u];
            packedMat[i * 4u + 2u] = sl.metallic[i * 2u + 0u];
            packedMat[i * 4u + 3u] = sl.metallic[i * 2u + 1u];
        }
        gl.texMat = createRgba8Tex(width_, height_, packedMat.data());
        layers_.push_back(std::move(gl));
    }
    activeLayerIdx_ = std::clamp(doc.activeLayerIndex(), 0, std::max(0, static_cast<int>(layers_.size()) - 1));
    displayMipmapsValid_ = false;
    displayUsingMipmaps_ = true;

    if (doc.importedNormalRgba().size() == pxCount * 4u) {
        ensureHeightResources();
        baseNormalTex_ = createRgba8Tex(width_, height_, doc.importedNormalRgba().data(), false);
    }
    if (doc.importedEmissiveRgba().size() == pxCount * 4u && !layers_.empty()) {
        ensureEmissiveResources();
        layers_[0].texEmissive = createRgba8Tex(width_, height_, doc.importedEmissiveRgba().data(), false);
    }

    if (runComposite) {
        compositeFull(true);
    }
    return true;
}

int GpuPaintPipeline::findLayerIndex(uint32_t id) const {
    for (size_t i = 0; i < layers_.size(); ++i) {
        if (layers_[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

void GpuPaintPipeline::blitSingleRect(GLuint srcTex, GLuint dstTex, const DirtyRect& r) {
    if (!r.valid) return;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, fboRead_);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, srcTex, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dstTex, 0);
    glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    GLenum drawBuf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &drawBuf);
    glBlitFramebuffer(r.x0, r.y0, r.x1 + 1, r.y1 + 1, r.x0, r.y0, r.x1 + 1, r.y1 + 1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

void GpuPaintPipeline::blitPairRect(GLuint srcTex0, GLuint srcTex1, GLuint dstTex0, GLuint dstTex1, const DirtyRect& r) {
    blitSingleRect(srcTex0, dstTex0, r);
    blitSingleRect(srcTex1, dstTex1, r);
}

void GpuPaintPipeline::readTexRect(GLuint tex, const DirtyRect& r, std::vector<uint8_t>& out) {
    if (!tex || !r.valid || r.width() <= 0 || r.height() <= 0) {
        out.clear();
        return;
    }
    int w = r.width();
    int h = r.height();
    out.assign(static_cast<size_t>(w) * h * 4u, 0u);
    glBindFramebuffer(GL_FRAMEBUFFER, fboRead_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        LOGE("readTexRect FBO incomplete: 0x%x (tex=%u rect=%d,%d %dx%d)",
             static_cast<unsigned>(status), tex, r.x0, r.y0, w, h);
    } else {
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(r.x0, r.y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, out.data());
        logGlError("readTexRect");
    }
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GpuPaintPipeline::writeTexRect(GLuint tex, const DirtyRect& r, const std::vector<uint8_t>& data) {
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, r.x0, r.y0, r.width(), r.height(), GL_RGBA, GL_UNSIGNED_BYTE, data.data());
}

void GpuPaintPipeline::beginStroke() {
    if (!ready_ || layers_.empty()) return;
    if (strokeActive_) return;
    const GpuLayer& layer = layers_[activeLayerIdx_];
    strokeActive_ = true;
    strokeLayerId_ = layer.id;
    strokeDirtyRect_.clear();

    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);
    blitPairRect(layer.texColor, layer.texMat, backupColorTex_, backupMatTex_, full);
    if (layer.texHeight && backupHeightTex_) blitSingleRect(layer.texHeight, backupHeightTex_, full);
    if (layer.texEmissive && backupEmissiveTex_) blitSingleRect(layer.texEmissive, backupEmissiveTex_, full);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GpuPaintPipeline::setDisplayTexMipFilter(bool useMipmaps) {
    if (displayUsingMipmaps_ == useMipmaps) return;
    displayUsingMipmaps_ = useMipmaps;
    const GLint filter = useMipmaps ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
    if (displayBaseColorTex_) {
        glBindTexture(GL_TEXTURE_2D, displayBaseColorTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    }
    if (displayMetalRoughTex_) {
        glBindTexture(GL_TEXTURE_2D, displayMetalRoughTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    }
}

void GpuPaintPipeline::bindDabGeometry(
    GLuint meshVbo,
    GLuint fallbackVao,
    GLsizei fallbackIndexCount,
    const std::vector<uint32_t>& indices,
    GLsizei& outCount
) {
    if (!indices.empty() && meshVbo && dabVao_ && dabIbo_) {
        glBindVertexArray(dabVao_);
        if (boundMeshVbo_ != meshVbo) {
            glBindBuffer(GL_ARRAY_BUFFER, meshVbo);
            constexpr GLsizei stride = 8 * sizeof(float);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
            glEnableVertexAttribArray(2);
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, dabIbo_);
            boundMeshVbo_ = meshVbo;
        }
        glBufferData(
            GL_ELEMENT_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(indices.size() * sizeof(uint32_t)),
            indices.data(),
            GL_STREAM_DRAW
        );
        outCount = static_cast<GLsizei>(indices.size());
    } else {
        glBindVertexArray(fallbackVao);
        outCount = fallbackIndexCount;
    }
}

void GpuPaintPipeline::stampDab2D(const GpuDabParams& dab) {
    if (!ready_ || layers_.empty() || !dab.dirtyRect.valid || !dab2dProgram_) return;
    if (!strokeActive_) beginStroke();
    GpuLayer& layer = layers_[activeLayerIdx_];
    updateBrushTip(dab.tipKind, dab.hardness);

    DirtyRect r = dab.dirtyRect;
    r.x0 = std::clamp(r.x0, 0, width_ - 1);
    r.y0 = std::clamp(r.y0, 0, height_ - 1);
    r.x1 = std::clamp(r.x1, 0, width_ - 1);
    r.y1 = std::clamp(r.y1, 0, height_ - 1);
    if (r.x1 < r.x0 || r.y1 < r.y0) return;

    const float ca = std::cos(dab.stampAngle);
    const float sa = std::sin(dab.stampAngle);
    const int usePart = (partMaskActive_ && partMaskTex_) ? 1 : 0;
    const int smartMode = hasBakedAoCurv_ ? dab.smartMaskMode : 0;
    GLuint partTex = usePart ? partMaskTex_ : defaultWhiteTex_;
    GLuint aoTex = hasBakedAoCurv_ ? bakedAoCurvTex_ : defaultWhiteTex_;

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    if (dab.paintColor || dab.paintRough || dab.paintMetal) {
        blitPairRect(layer.texColor, layer.texMat, scratchColorTex_, scratchMatTex_, r);
        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.texColor, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, layer.texMat, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);
        glViewport(0, 0, width_, height_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x0, r.y0, r.width(), r.height());

        glUseProgram(dab2dProgram_);
        glUniform2f(uD2Center_, dab.uvCenterX, dab.uvCenterY);
        glUniform1f(uD2Radius_, dab.uvRadiusPx);
        glUniform2f(uD2RotCS_, ca, sa);
        glUniform1f(uD2Opacity_, dab.opacity);
        glUniform3f(uD2Color_, dab.r, dab.g, dab.b);
        glUniform1f(uD2Rough_, dab.roughness);
        glUniform1f(uD2Metal_, dab.metallic);
        glUniform1i(uD2Erase_, dab.erase ? 1 : 0);
        glUniform1i(uD2PaintColor_, dab.paintColor ? 1 : 0);
        glUniform1i(uD2PaintRough_, dab.paintRough ? 1 : 0);
        glUniform1i(uD2PaintMetal_, dab.paintMetal ? 1 : 0);
        glUniform1i(uD2UsePartMask_, usePart);
        glUniform1i(uD2SmartMaskMode_, smartMode);
        glUniform1f(uD2SmartMaskStr_, dab.smartMaskStrength);

        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, brushTipTex_); glUniform1i(uD2Tip_, 0);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, uvMaskTex_); glUniform1i(uD2UvMask_, 1);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, scratchColorTex_); glUniform1i(uD2ScratchColor_, 2);
        glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, scratchMatTex_); glUniform1i(uD2ScratchMat_, 3);
        glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, partTex); glUniform1i(uD2PartMask_, 4);
        glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, aoTex); glUniform1i(uD2AoCurv_, 5);

        glBindVertexArray(emptyVao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glDisable(GL_SCISSOR_TEST);
    }

    if ((dab.paintHeight || dab.paintEmissive) && extraDab2dProgram_) {
        if (!layer.texHeight) ensureLayerHeightTex(layer);
        if (!layer.texEmissive) ensureLayerEmissiveTex(layer);
        blitPairRect(layer.texHeight, layer.texEmissive, scratchHeightTex_, scratchEmissiveTex_, r);
        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.texHeight, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, layer.texEmissive, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);
        glViewport(0, 0, width_, height_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x0, r.y0, r.width(), r.height());

        glUseProgram(extraDab2dProgram_);
        glUniform2f(uED2Center_, dab.uvCenterX, dab.uvCenterY);
        glUniform1f(uED2Radius_, dab.uvRadiusPx);
        glUniform2f(uED2RotCS_, ca, sa);
        glUniform1f(uED2Opacity_, dab.opacity);
        glUniform1f(uED2Height_, dab.heightVal);
        glUniform3f(uED2Emissive_, dab.emR, dab.emG, dab.emB);
        glUniform1i(uED2Erase_, dab.erase ? 1 : 0);
        glUniform1i(uED2PaintHeight_, dab.paintHeight ? 1 : 0);
        glUniform1i(uED2PaintEmissive_, dab.paintEmissive ? 1 : 0);
        glUniform1i(uED2UsePartMask_, usePart);
        glUniform1i(uED2SmartMaskMode_, smartMode);
        glUniform1f(uED2SmartMaskStr_, dab.smartMaskStrength);

        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, brushTipTex_); glUniform1i(uED2Tip_, 0);
        glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, uvMaskTex_); glUniform1i(uED2UvMask_, 1);
        glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, scratchHeightTex_); glUniform1i(uED2ScratchHeight_, 2);
        glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, scratchEmissiveTex_); glUniform1i(uED2ScratchEm_, 3);
        glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, partTex); glUniform1i(uED2PartMask_, 4);
        glActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, aoTex); glUniform1i(uED2AoCurv_, 5);

        glBindVertexArray(emptyVao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glDisable(GL_SCISSOR_TEST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    strokeDirtyRect_.expandRect(r, width_, height_);
    dilationDirty_ = true;
}

void GpuPaintPipeline::stampDab(GLuint meshVbo, GLuint meshVao, GLsizei indexCount, const GpuDabParams& dab) {
    if (dab.is2dUv) {
        stampDab2D(dab);
        return;
    }
    if (!ready_ || layers_.empty() || !dab.dirtyRect.valid || !meshVao || indexCount <= 0) return;

    if (!strokeActive_) beginStroke();
    GpuLayer& layer = layers_[activeLayerIdx_];
    updateBrushTip(dab.tipKind, dab.hardness);

    DirtyRect r = dab.dirtyRect;
    r.x0 = std::clamp(r.x0, 0, width_ - 1);
    r.y0 = std::clamp(r.y0, 0, height_ - 1);
    r.x1 = std::clamp(r.x1, 0, width_ - 1);
    r.y1 = std::clamp(r.y1, 0, height_ - 1);
    if (r.x1 < r.x0 || r.y1 < r.y0) return;

    Vec3 tang, bitang;
    computeStampFrame(dab.hitNormal, dab.stampAngle, tang, bitang);
    const int usePart = (partMaskActive_ && partMaskTex_) ? 1 : 0;
    const int smartMode = hasBakedAoCurv_ ? dab.smartMaskMode : 0;
    GLuint partTex = usePart ? partMaskTex_ : defaultWhiteTex_;
    GLuint aoTex = hasBakedAoCurv_ ? bakedAoCurvTex_ : defaultWhiteTex_;

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    GLsizei drawCount = 0;
    if (dab.paintColor || dab.paintRough || dab.paintMetal) {
        blitPairRect(layer.texColor, layer.texMat, scratchColorTex_, scratchMatTex_, r);

        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.texColor, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, layer.texMat, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);

        glViewport(0, 0, width_, height_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x0, r.y0, r.width(), r.height());

        glUseProgram(dabProgram_);
        glUniform3f(uDabHitPos_, dab.hitPos.x, dab.hitPos.y, dab.hitPos.z);
        glUniform3f(uDabHitNormal_, dab.hitNormal.x, dab.hitNormal.y, dab.hitNormal.z);
        glUniform3f(uDabTangent_, tang.x, tang.y, tang.z);
        glUniform3f(uDabBitangent_, bitang.x, bitang.y, bitang.z);
        glUniform1f(uDabWorldRadius_, dab.worldRadius);
        glUniform1f(uDabOpacity_, dab.opacity);
        glUniform3f(uDabColor_, dab.r, dab.g, dab.b);
        glUniform1f(uDabRough_, dab.roughness);
        glUniform1f(uDabMetal_, dab.metallic);
        glUniform1i(uDabErase_, dab.erase ? 1 : 0);
        glUniform1i(uDabPaintColor_, dab.paintColor ? 1 : 0);
        glUniform1i(uDabPaintRough_, dab.paintRough ? 1 : 0);
        glUniform1i(uDabPaintMetal_, dab.paintMetal ? 1 : 0);
        glUniform1i(uDabUsePickup_, dab.usePickup ? 1 : 0);
        glUniform1i(uDabUsePartMask_, usePart);
        glUniform1i(uDabSmartMaskMode_, smartMode);
        glUniform1f(uDabSmartMaskStr_, dab.smartMaskStrength);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, brushTipTex_);
        glUniform1i(uDabTip_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, scratchColorTex_);
        glUniform1i(uDabScratchColor_, 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, scratchMatTex_);
        glUniform1i(uDabScratchMat_, 2);
        if (dab.usePickup) {
            glActiveTexture(GL_TEXTURE3);
            glBindTexture(GL_TEXTURE_2D, smudgePickupColorTex_);
            glUniform1i(uDabPickupColor_, 3);
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, smudgePickupMatTex_);
            glUniform1i(uDabPickupMat_, 4);
        }
        glActiveTexture(GL_TEXTURE5);
        glBindTexture(GL_TEXTURE_2D, partTex);
        glUniform1i(uDabPartMask_, 5);
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, aoTex);
        glUniform1i(uDabAoCurv_, 6);

        bindDabGeometry(meshVbo, meshVao, indexCount, dab.triIndices, drawCount);
        glDrawElements(GL_TRIANGLES, drawCount, GL_UNSIGNED_INT, nullptr);
        glBindVertexArray(0);
        glDisable(GL_SCISSOR_TEST);
    }

    // Optional lazy Height + Emissive dab pass
    if (!dab.usePickup && (dab.paintHeight || dab.paintEmissive)) {
        if (!layer.texHeight) ensureLayerHeightTex(layer);
        if (!layer.texEmissive) ensureLayerEmissiveTex(layer);

        glDisable(GL_SCISSOR_TEST);
        blitPairRect(layer.texHeight, layer.texEmissive, scratchHeightTex_, scratchEmissiveTex_, r);

        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.texHeight, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, layer.texEmissive, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);

        glViewport(0, 0, width_, height_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x0, r.y0, r.width(), r.height());

        glUseProgram(extraDabProgram_);
        glUniform3f(uEDabHitPos_, dab.hitPos.x, dab.hitPos.y, dab.hitPos.z);
        glUniform3f(uEDabHitNormal_, dab.hitNormal.x, dab.hitNormal.y, dab.hitNormal.z);
        glUniform3f(uEDabTangent_, tang.x, tang.y, tang.z);
        glUniform3f(uEDabBitangent_, bitang.x, bitang.y, bitang.z);
        glUniform1f(uEDabWorldRadius_, dab.worldRadius);
        glUniform1f(uEDabOpacity_, dab.opacity);
        glUniform1f(uEDabHeight_, dab.heightVal);
        glUniform3f(uEDabEmissive_, dab.emR, dab.emG, dab.emB);
        glUniform1i(uEDabErase_, dab.erase ? 1 : 0);
        glUniform1i(uEDabPaintHeight_, dab.paintHeight ? 1 : 0);
        glUniform1i(uEDabPaintEmissive_, dab.paintEmissive ? 1 : 0);
        glUniform1i(uEDabUsePartMask_, usePart);
        glUniform1i(uEDabSmartMaskMode_, smartMode);
        glUniform1f(uEDabSmartMaskStr_, dab.smartMaskStrength);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, brushTipTex_);
        glUniform1i(uEDabTip_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, scratchHeightTex_);
        glUniform1i(uEDabScratchHeight_, 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, scratchEmissiveTex_);
        glUniform1i(uEDabScratchEm_, 2);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, partTex);
        glUniform1i(uEDabPartMask_, 3);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, aoTex);
        glUniform1i(uEDabAoCurv_, 4);

        bindDabGeometry(meshVbo, meshVao, indexCount, dab.triIndices, drawCount);
        glDrawElements(GL_TRIANGLES, drawCount, GL_UNSIGNED_INT, nullptr);
        glBindVertexArray(0);
        glDisable(GL_SCISSOR_TEST);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    strokeDirtyRect_.expandRect(r, width_, height_);
    dilationDirty_ = true;
}

void GpuPaintPipeline::beginSmudge(int tx, int ty) {
    if (!ready_ || !smudgePickupProgram_ || !smudgePickupColorTex_ || !smudgePickupMatTex_) return;
    int cx = std::clamp(tx, 0, width_ - 1);
    int cy = std::clamp(ty, 0, height_ - 1);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, smudgePickupColorTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, smudgePickupMatTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, bufs);
    glViewport(0, 0, 1, 1);

    glUseProgram(smudgePickupProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, displayBaseColorTex_);
    glUniform1i(uSmudgeSrcBase_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, displayMetalRoughTex_);
    glUniform1i(uSmudgeSrcMR_, 1);
    glUniform2i(uSmudgeSampleCoord_, cx, cy);

    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    smudgeHasPickup_ = true;
}

void GpuPaintPipeline::stampSmudge(GLuint meshVbo, GLuint meshVao, GLsizei indexCount, int hitTx, int hitTy, const GpuDabParams& dab) {
    if (!ready_ || layers_.empty() || !dab.dirtyRect.valid || !meshVao || indexCount <= 0) return;
    if (!strokeActive_) beginStroke();
    if (!smudgeHasPickup_) beginSmudge(hitTx, hitTy);

    // Stamp current GPU pickup texture onto active layer via scissor dab (zero glReadPixels)
    GpuDabParams sd = dab;
    sd.erase = false;
    sd.usePickup = true;
    stampDab(meshVbo, meshVao, indexCount, sd);

    // Blend a fraction of underlying surface texel into 1x1 pickup texture on GPU
    int cx = std::clamp(hitTx, 0, width_ - 1);
    int cy = std::clamp(hitTy, 0, height_ - 1);
    float charge = clampf(0.45f + 0.45f * dab.opacity, 0.35f, 0.90f);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendColor(0.0f, 0.0f, 0.0f, charge);
    glBlendFunc(GL_ONE_MINUS_CONSTANT_ALPHA, GL_CONSTANT_ALPHA);

    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, smudgePickupColorTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, smudgePickupMatTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, bufs);
    glViewport(0, 0, 1, 1);

    glUseProgram(smudgePickupProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, displayBaseColorTex_);
    glUniform1i(uSmudgeSrcBase_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, displayMetalRoughTex_);
    glUniform1i(uSmudgeSrcMR_, 1);
    glUniform2i(uSmudgeSampleCoord_, cx, cy);

    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GpuPaintPipeline::buildGpuUvMask(GLuint meshVao, GLsizei indexCount) {
    if (!ready_ || !uvMaskTex_ || !meshVao || indexCount <= 0) return;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, uvMaskTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    const GLenum buf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &buf);
    checkFboStatus("buildGpuUvMask");
    glViewport(0, 0, width_, height_);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(maskProgram_);
    glBindVertexArray(meshVao);
    glDrawElements(GL_TRIANGLES, indexCount, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    // Re-run full dilation now that exact GPU UV mask is ready
    compositeFull(true);
}

bool GpuPaintPipeline::resizeCanvasPreservingLayers(int newW, int newH, GLuint meshVao, GLsizei indexCount) {
    if (!ready_ || newW <= 0 || newH <= 0) return false;
    newW = std::min(newW, maxTexSize_);
    newH = std::min(newH, maxTexSize_);
    if (newW == width_ && newH == height_) return true;

    const int oldW = width_;
    const int oldH = height_;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    auto blitResize = [&](GLuint srcTex, GLuint dstTex) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fboRead_);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, srcTex, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dstTex, 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
        glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        const GLenum db = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &db);
        glBlitFramebuffer(0, 0, oldW, oldH, 0, 0, newW, newH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    };

    // Linearly resample every existing layer texture to the new resolution
    for (auto& l : layers_) {
        GLuint newC = createRgba8Tex(newW, newH, nullptr, false);
        GLuint newM = createRgba8Tex(newW, newH, nullptr, false);
        blitResize(l.texColor, newC);
        blitResize(l.texMat, newM);
        glDeleteTextures(1, &l.texColor);
        glDeleteTextures(1, &l.texMat);
        l.texColor = newC;
        l.texMat = newM;
        if (l.texHeight) {
            GLuint newHTex = createRgba8Tex(newW, newH, nullptr, false);
            blitResize(l.texHeight, newHTex);
            glDeleteTextures(1, &l.texHeight);
            l.texHeight = newHTex;
        }
        if (l.texEmissive) {
            GLuint newETex = createRgba8Tex(newW, newH, nullptr, false);
            blitResize(l.texEmissive, newETex);
            glDeleteTextures(1, &l.texEmissive);
            l.texEmissive = newETex;
        }
    }

    if (baseNormalTex_) {
        GLuint newBN = createRgba8Tex(newW, newH, nullptr, false);
        blitResize(baseNormalTex_, newBN);
        glDeleteTextures(1, &baseNormalTex_);
        baseNormalTex_ = newBN;
    }

    detachFboAttachments();
    auto del = [](GLuint& t) { if (t) { glDeleteTextures(1, &t); t = 0; } };
    del(scratchColorTex_);
    del(scratchMatTex_);
    del(compBaseColorTex_);
    del(compMetalRoughTex_);
    del(displayBaseColorTex_);
    del(displayMetalRoughTex_);
    del(backupColorTex_);
    del(backupMatTex_);
    del(compHeightTex_);
    del(scratchHeightTex_);
    del(displayNormalTex_);
    del(backupHeightTex_);
    del(baseNormalTex_);
    del(compEmissiveTex_);
    del(scratchEmissiveTex_);
    del(displayEmissiveTex_);
    del(backupEmissiveTex_);
    del(uvMaskTex_);
    del(partMaskTex_);
    del(bakedAoCurvTex_);
    partMaskActive_ = false;
    hasBakedAoCurv_ = false;
    del(dilMaskA_);
    del(dilMaskB_);

    width_ = newW;
    height_ = newH;

    scratchColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    scratchMatTex_ = createRgba8Tex(width_, height_, nullptr, false);
    compBaseColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    compMetalRoughTex_ = createRgba8Tex(width_, height_, nullptr, false);
    displayBaseColorTex_ = createRgba8Tex(width_, height_, nullptr, true);
    displayMetalRoughTex_ = createRgba8Tex(width_, height_, nullptr, true);
    backupColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    backupMatTex_ = createRgba8Tex(width_, height_, nullptr, false);
    uvMaskTex_ = createR8Tex(width_, height_);
    dilMaskA_ = createR8Tex(width_, height_);
    dilMaskB_ = createR8Tex(width_, height_);

    if (baseNormalTex_ || hasAnyHeightLayer()) {
        ensureHeightResources();
    }
    if (hasAnyEmissiveLayer()) {
        ensureEmissiveResources();
    }

    undoStack_.clear();
    redoStack_.clear();
    strokeActive_ = false;
    strokeDirtyRect_.clear();
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    buildGpuUvMask(meshVao, indexCount);
    return true;
}

void GpuPaintPipeline::stampBlur(GLuint meshVbo, GLuint meshVao, GLsizei indexCount, const GpuDabParams& dab) {
    if (!ready_ || layers_.empty() || !dab.dirtyRect.valid || !meshVao || indexCount <= 0) return;
    if (!strokeActive_) beginStroke();

    GpuLayer& layer = layers_[activeLayerIdx_];
    updateBrushTip(dab.tipKind, dab.hardness);

    int pad = static_cast<int>(std::ceil(dab.blurStep * 2.5f)) + 3;
    DirtyRect r = dab.dirtyRect;
    r.x0 = std::clamp(r.x0 - pad, 0, width_ - 1);
    r.y0 = std::clamp(r.y0 - pad, 0, height_ - 1);
    r.x1 = std::clamp(r.x1 + pad, 0, width_ - 1);
    r.y1 = std::clamp(r.y1 + pad, 0, height_ - 1);
    if (r.x1 < r.x0 || r.y1 < r.y0) return;

    // Ensure compBaseColorTex_ / compMetalRoughTex_ are fresh on this rect before sampling (no dilation/mipmaps)
    compositeDirtyRect(r, DilationMode::None);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    blitPairRect(layer.texColor, layer.texMat, scratchColorTex_, scratchMatTex_, r);

    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.texColor, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, layer.texMat, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, bufs);

    glViewport(0, 0, width_, height_);
    glEnable(GL_SCISSOR_TEST);
    glScissor(r.x0, r.y0, r.width(), r.height());

    glUseProgram(blurProgram_);
    glUniform3f(uBlurHitPos_, dab.hitPos.x, dab.hitPos.y, dab.hitPos.z);
    glUniform3f(uBlurHitNormal_, dab.hitNormal.x, dab.hitNormal.y, dab.hitNormal.z);
    glUniform1f(uBlurWorldRadius_, dab.worldRadius);
    glUniform1f(uBlurStrength_, dab.opacity);
    glUniform1f(uBlurStep_, dab.blurStep);
    glUniform1i(uBlurPaintColor_, dab.paintColor ? 1 : 0);
    glUniform1i(uBlurPaintRough_, dab.paintRough ? 1 : 0);
    glUniform1i(uBlurPaintMetal_, dab.paintMetal ? 1 : 0);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, brushTipTex_);
    glUniform1i(uBlurTip_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, scratchColorTex_);
    glUniform1i(uBlurScratchColor_, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, scratchMatTex_);
    glUniform1i(uBlurScratchMat_, 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, compBaseColorTex_);
    glUniform1i(uBlurCompBase_, 3);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, compMetalRoughTex_);
    glUniform1i(uBlurCompMR_, 4);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, uvMaskTex_);
    glUniform1i(uBlurUvMask_, 5);

    GLsizei drawCount = 0;
    bindDabGeometry(meshVbo, meshVao, indexCount, dab.triIndices, drawCount);
    glDrawElements(GL_TRIANGLES, drawCount, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);

    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    strokeDirtyRect_.expandRect(r, width_, height_);
    dilationDirty_ = true;
}

void GpuPaintPipeline::endStroke() {
    smudgeHasPickup_ = false;
    if (!strokeActive_) return;
    strokeActive_ = false;
    if (!strokeDirtyRect_.valid) return;

    int idx = findLayerIndex(strokeLayerId_);
    if (idx >= 0) {
        GpuUndoRecord rec;
        rec.kind = GpuUndoRecord::Kind::StrokeRect;
        rec.layerId = strokeLayerId_;
        rec.before.rect = strokeDirtyRect_;
        rec.after.rect = strokeDirtyRect_;
        readTexRect(backupColorTex_, strokeDirtyRect_, rec.before.colorBytes);
        readTexRect(backupMatTex_, strokeDirtyRect_, rec.before.matBytes);
        readTexRect(layers_[idx].texColor, strokeDirtyRect_, rec.after.colorBytes);
        readTexRect(layers_[idx].texMat, strokeDirtyRect_, rec.after.matBytes);
        if (layers_[idx].texHeight && backupHeightTex_) {
            rec.before.hadHeight = rec.after.hadHeight = true;
            readTexRect(backupHeightTex_, strokeDirtyRect_, rec.before.heightBytes);
            readTexRect(layers_[idx].texHeight, strokeDirtyRect_, rec.after.heightBytes);
        }
        if (layers_[idx].texEmissive && backupEmissiveTex_) {
            rec.before.hadEmissive = rec.after.hadEmissive = true;
            readTexRect(backupEmissiveTex_, strokeDirtyRect_, rec.before.emissiveBytes);
            readTexRect(layers_[idx].texEmissive, strokeDirtyRect_, rec.after.emissiveBytes);
        }
        pushUndo(std::move(rec));

        // Run full 8-pass GPU seam dilation + mipmaps once at stroke end
        runDilationPass(&strokeDirtyRect_, 8, true);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    strokeDirtyRect_.clear();
}

void GpuPaintPipeline::fillActiveLayer(const GpuFillParams& params) {
    if (!ready_ || layers_.empty()) return;
    if (!params.paintColor && !params.paintRough && !params.paintMetal && !params.paintHeight && !params.paintEmissive) return;

    GpuLayer& layer = layers_[activeLayerIdx_];
    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    const int usePart = (partMaskActive_ && partMaskTex_) ? 1 : 0;
    const int smartMode = hasBakedAoCurv_ ? params.smartMaskMode : 0;
    GLuint partTex = usePart ? partMaskTex_ : defaultWhiteTex_;
    GLuint aoTex = hasBakedAoCurv_ ? bakedAoCurvTex_ : defaultWhiteTex_;

    GpuUndoRecord rec;
    rec.kind = GpuUndoRecord::Kind::StrokeRect;
    rec.layerId = layer.id;
    rec.before.rect = full;
    rec.after.rect = full;
    readTexRect(layer.texColor, full, rec.before.colorBytes);
    readTexRect(layer.texMat, full, rec.before.matBytes);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    if (params.paintColor || params.paintRough || params.paintMetal) {
        blitPairRect(layer.texColor, layer.texMat, scratchColorTex_, scratchMatTex_, full);

        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.texColor, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, layer.texMat, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);
        glViewport(0, 0, width_, height_);
        if (!checkFboStatus("fillActiveLayer")) {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            return;
        }

        glUseProgram(fillProgram_);
        glUniform3f(uFillColor_, params.r, params.g, params.b);
        glUniform1f(uFillRough_, params.roughness);
        glUniform1f(uFillMetal_, params.metallic);
        glUniform1f(uFillOpacity_, params.opacity);
        glUniform1i(uFillPaintColor_, params.paintColor ? 1 : 0);
        glUniform1i(uFillPaintRough_, params.paintRough ? 1 : 0);
        glUniform1i(uFillPaintMetal_, params.paintMetal ? 1 : 0);
        glUniform1i(uFillUsePartMask_, usePart);
        glUniform1i(uFillSmartMaskMode_, smartMode);
        glUniform1f(uFillSmartMaskStr_, params.smartMaskStrength);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, uvMaskTex_);
        glUniform1i(uFillUvMask_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, scratchColorTex_);
        glUniform1i(uFillScratchColor_, 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, scratchMatTex_);
        glUniform1i(uFillScratchMat_, 2);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, partTex);
        glUniform1i(uFillPartMask_, 3);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, aoTex);
        glUniform1i(uFillAoCurv_, 4);

        glBindVertexArray(emptyVao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
    }

    if (params.paintHeight || params.paintEmissive) {
        if (!layer.texHeight) ensureLayerHeightTex(layer);
        if (!layer.texEmissive) ensureLayerEmissiveTex(layer);
        rec.before.hadHeight = rec.after.hadHeight = true;
        rec.before.hadEmissive = rec.after.hadEmissive = true;
        readTexRect(layer.texHeight, full, rec.before.heightBytes);
        readTexRect(layer.texEmissive, full, rec.before.emissiveBytes);

        blitPairRect(layer.texHeight, layer.texEmissive, scratchHeightTex_, scratchEmissiveTex_, full);
        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, layer.texHeight, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, layer.texEmissive, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, bufs);
        glViewport(0, 0, width_, height_);

        glUseProgram(extraFillProgram_);
        glUniform1f(uEFillHeight_, params.heightVal);
        glUniform3f(uEFillEmissive_, params.emR, params.emG, params.emB);
        glUniform1f(uEFillOpacity_, params.opacity);
        glUniform1i(uEFillPaintHeight_, params.paintHeight ? 1 : 0);
        glUniform1i(uEFillPaintEmissive_, params.paintEmissive ? 1 : 0);
        glUniform1i(uEFillUsePartMask_, usePart);
        glUniform1i(uEFillSmartMaskMode_, smartMode);
        glUniform1f(uEFillSmartMaskStr_, params.smartMaskStrength);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, uvMaskTex_);
        glUniform1i(uEFillUvMask_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, scratchHeightTex_);
        glUniform1i(uEFillScratchHeight_, 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, scratchEmissiveTex_);
        glUniform1i(uEFillScratchEm_, 2);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, partTex);
        glUniform1i(uEFillPartMask_, 3);
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, aoTex);
        glUniform1i(uEFillAoCurv_, 4);

        glBindVertexArray(emptyVao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);

        readTexRect(layer.texHeight, full, rec.after.heightBytes);
        readTexRect(layer.texEmissive, full, rec.after.emissiveBytes);
    }

    readTexRect(layer.texColor, full, rec.after.colorBytes);
    readTexRect(layer.texMat, full, rec.after.matBytes);
    pushUndo(std::move(rec));

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    compositeFull(true);
}

void GpuPaintPipeline::runDilationPass(const DirtyRect* optRect, int passes, bool generateMipmaps) {
    DirtyRect r;
    if (optRect && optRect->valid) {
        int pad = passes + 4;
        r.expand(optRect->x0 - pad, optRect->y0 - pad, width_, height_);
        r.expand(optRect->x1 + pad, optRect->y1 + pad, width_, height_);
    } else {
        r.expand(0, 0, width_, height_);
        r.expand(width_ - 1, height_ - 1, width_, height_);
    }

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    // Seed ping-pong buffers inside dirty rect from comp* + exact uvMaskTex_
    blitPairRect(compBaseColorTex_, compMetalRoughTex_, displayBaseColorTex_, displayMetalRoughTex_, r);
    blitSingleRect(uvMaskTex_, dilMaskA_, r);

    glUseProgram(dilateProgram_);
    glBindVertexArray(emptyVao_);
    const GLenum bufs[3] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2};

    // Ping-pong passes (must be even so final output lands in displayBaseColorTex_/displayMetalRoughTex_)
    const int kDilatePasses = std::max(2, (passes % 2 == 0) ? passes : (passes + 1));
    for (int pass = 0; pass < kDilatePasses; ++pass) {
        bool even = (pass % 2 == 0);
        GLuint srcBase = even ? displayBaseColorTex_ : scratchColorTex_;
        GLuint srcMR   = even ? displayMetalRoughTex_ : scratchMatTex_;
        GLuint srcMask = even ? dilMaskA_ : dilMaskB_;

        GLuint dstBase = even ? scratchColorTex_ : displayBaseColorTex_;
        GLuint dstMR   = even ? scratchMatTex_ : displayMetalRoughTex_;
        GLuint dstMask = even ? dilMaskB_ : dilMaskA_;

        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dstBase, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, dstMR, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, dstMask, 0);
        glDrawBuffers(3, bufs);

        glViewport(0, 0, width_, height_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x0, r.y0, r.width(), r.height());

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, srcBase);
        glUniform1i(uDilSrcBase_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, srcMR);
        glUniform1i(uDilSrcMR_, 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, srcMask);
        glUniform1i(uDilSrcMask_, 2);

        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    if (generateMipmaps) {
        // Regenerate mipmaps after dilation so zoomed-out views never sample dark/white seam fringes
        glBindTexture(GL_TEXTURE_2D, displayBaseColorTex_);
        glGenerateMipmap(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, displayMetalRoughTex_);
        glGenerateMipmap(GL_TEXTURE_2D);
        setDisplayTexMipFilter(true);
        displayMipmapsValid_ = true;
        dilationDirty_ = false;
    } else {
        setDisplayTexMipFilter(false);
        displayMipmapsValid_ = false;
        dilationDirty_ = true;
    }
}

void GpuPaintPipeline::compositeDirtyRect(const DirtyRect& rect, DilationMode mode) {
    if (!ready_ || !rect.valid || width_ <= 0 || height_ <= 0) return;
    DirtyRect r = rect;
    r.x0 = std::clamp(r.x0, 0, width_ - 1);
    r.y0 = std::clamp(r.y0, 0, height_ - 1);
    r.x1 = std::clamp(r.x1, 0, width_ - 1);
    r.y1 = std::clamp(r.y1, 0, height_ - 1);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};

    GLuint curBase = compBaseColorTex_;
    GLuint curMR   = compMetalRoughTex_;
    GLuint nxtBase = scratchColorTex_;
    GLuint nxtMR   = scratchMatTex_;

    // Clear initial accumulator inside dirty rect
    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, curBase, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, curMR, 0);
    glDrawBuffers(2, bufs);
    glViewport(0, 0, width_, height_);
    glEnable(GL_SCISSOR_TEST);
    glScissor(r.x0, r.y0, r.width(), r.height());
    const float clearBase[4] = {0.22f, 0.23f, 0.26f, 1.0f};
    const float clearMR[4] = {1.0f, 0.55f, 0.0f, 1.0f};
    glClearBufferfv(GL_COLOR, 0, clearBase);
    glClearBufferfv(GL_COLOR, 1, clearMR);

    // True ping-pong blend visible layers without per-layer glBlitFramebuffer
    glUseProgram(compositeProgram_);
    glBindVertexArray(emptyVao_);
    for (const auto& layer : layers_) {
        if (!layer.visible || layer.opacity <= 0.001f) continue;

        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nxtBase, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, nxtMR, 0);
        glDrawBuffers(2, bufs);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, layer.texColor);
        glUniform1i(uCompLayerColor_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, layer.texMat);
        glUniform1i(uCompLayerMat_, 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, curBase);
        glUniform1i(uCompScratchBase_, 2);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, curMR);
        glUniform1i(uCompScratchMR_, 3);
        glUniform1f(uCompOpacity_, layer.opacity);
        glUniform1i(uCompBlendMode_, layer.blendMode);

        glDrawArrays(GL_TRIANGLES, 0, 3);
        std::swap(curBase, nxtBase);
        std::swap(curMR, nxtMR);
    }
    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);

    // Ensure final composited result always lives in compBaseColorTex_ / compMetalRoughTex_
    if (curBase != compBaseColorTex_) {
        blitPairRect(curBase, curMR, compBaseColorTex_, compMetalRoughTex_, r);
    }

    // Lazily composite height->normal and emissive over dirty rect if any layer uses them
    const int extraDilatePasses = (mode == DilationMode::FullWithMip) ? 4 : 2;
    if (hasAnyNormalData()) {
        compositeHeightAndNormal(r, extraDilatePasses);
    }
    if (hasAnyEmissiveLayer()) {
        compositeEmissive(r, extraDilatePasses);
    }

    if (mode == DilationMode::FullWithMip) {
        runDilationPass(&r, 8, true);
    } else if (mode == DilationMode::FastNoMip) {
        // Fast 2-pass dilation without mipmap regen during active strokes
        runDilationPass(&r, 2, false);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GpuPaintPipeline::compositeFull(bool runDilation) {
    if (width_ <= 0 || height_ <= 0) return;
    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);
    compositeDirtyRect(full, runDilation ? DilationMode::FullWithMip : DilationMode::FastNoMip);
}

void GpuPaintPipeline::ensureDilated() {
    if (ready_ && (dilationDirty_ || !displayMipmapsValid_)) {
        runDilationPass(nullptr, 8, true);
    }
}

void GpuPaintPipeline::dilateSingleTex(GLuint targetTex, GLuint scratchTex, const DirtyRect& rect, int passes) {
    if (!ready_ || !dilateSingleProgram_ || !targetTex || !scratchTex || !uvMaskTex_) return;
    DirtyRect r;
    int pad = passes + 2;
    r.expand(rect.x0 - pad, rect.y0 - pad, width_, height_);
    r.expand(rect.x1 + pad, rect.y1 + pad, width_, height_);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    blitSingleRect(uvMaskTex_, dilMaskA_, r);

    glUseProgram(dilateSingleProgram_);
    glBindVertexArray(emptyVao_);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    const int kPasses = std::max(2, (passes % 2 == 0) ? passes : (passes + 1));

    for (int pass = 0; pass < kPasses; ++pass) {
        bool even = (pass % 2 == 0);
        GLuint srcTex = even ? targetTex : scratchTex;
        GLuint srcMask = even ? dilMaskA_ : dilMaskB_;
        GLuint dstTex = even ? scratchTex : targetTex;
        GLuint dstMask = even ? dilMaskB_ : dilMaskA_;

        glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, dstTex, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, dstMask, 0);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
        glDrawBuffers(2, bufs);
        glViewport(0, 0, width_, height_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(r.x0, r.y0, r.width(), r.height());

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, srcTex);
        glUniform1i(uDil1SrcTex_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, srcMask);
        glUniform1i(uDil1SrcMask_, 1);

        glDrawArrays(GL_TRIANGLES, 0, 3);
    }

    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void GpuPaintPipeline::compositeHeightAndNormal(const DirtyRect& rect, int dilatePasses) {
    if (!compHeightTex_ || !displayNormalTex_ || !heightCompProgram_ || !heightToNormalProgram_) return;
    DirtyRect r;
    r.expand(rect.x0 - 3, rect.y0 - 3, width_, height_);
    r.expand(rect.x1 + 3, rect.y1 + 3, width_, height_);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    const GLenum db = GL_COLOR_ATTACHMENT0;

    GLuint curH = compHeightTex_;
    GLuint nxtH = scratchHeightTex_;
    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, curH, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    glDrawBuffers(1, &db);
    glViewport(0, 0, width_, height_);
    glEnable(GL_SCISSOR_TEST);
    glScissor(r.x0, r.y0, r.width(), r.height());
    const float neutralH[4] = {0.5f, 0.5f, 0.5f, 1.0f};
    glClearBufferfv(GL_COLOR, 0, neutralH);

    glUseProgram(heightCompProgram_);
    glBindVertexArray(emptyVao_);
    for (const auto& layer : layers_) {
        if (!layer.visible || !layer.texHeight || layer.opacity <= 0.001f) continue;
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nxtH, 0);
        glDrawBuffers(1, &db);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, layer.texHeight);
        glUniform1i(uHCompLayer_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, curH);
        glUniform1i(uHCompScratch_, 1);
        glUniform1f(uHCompOpacity_, layer.opacity);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        std::swap(curH, nxtH);
    }
    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);
    if (curH != compHeightTex_) {
        blitSingleRect(curH, compHeightTex_, r);
    }

    // 3x3 Sobel Height -> Tangent-Space Normal over padded dirty rect
    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, displayNormalTex_, 0);
    glDrawBuffers(1, &db);
    glViewport(0, 0, width_, height_);
    glEnable(GL_SCISSOR_TEST);
    glScissor(r.x0, r.y0, r.width(), r.height());
    glUseProgram(heightToNormalProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, compHeightTex_);
    glUniform1i(uH2NSrc_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, uvMaskTex_);
    glUniform1i(uH2NUvMask_, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, baseNormalTex_ ? baseNormalTex_ : defaultWhiteTex_);
    glUniform1i(uH2NBaseNormal_, 2);
    glUniform1i(uH2NHasBaseNormal_, baseNormalTex_ ? 1 : 0);
    glUniform1f(uH2NStrength_, 10.0f);
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);

    dilateSingleTex(displayNormalTex_, scratchHeightTex_, r, dilatePasses);
}

void GpuPaintPipeline::compositeEmissive(const DirtyRect& rect, int dilatePasses) {
    if (!compEmissiveTex_ || !displayEmissiveTex_ || !emissiveCompProgram_) return;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    const GLenum db = GL_COLOR_ATTACHMENT0;

    GLuint curE = displayEmissiveTex_;
    GLuint nxtE = scratchEmissiveTex_;
    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, curE, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    glDrawBuffers(1, &db);
    glViewport(0, 0, width_, height_);
    glEnable(GL_SCISSOR_TEST);
    glScissor(rect.x0, rect.y0, rect.width(), rect.height());
    const float blackE[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    glClearBufferfv(GL_COLOR, 0, blackE);

    glUseProgram(emissiveCompProgram_);
    glBindVertexArray(emptyVao_);
    for (const auto& layer : layers_) {
        if (!layer.visible || !layer.texEmissive || layer.opacity <= 0.001f) continue;
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, nxtE, 0);
        glDrawBuffers(1, &db);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, layer.texEmissive);
        glUniform1i(uECompLayer_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, curE);
        glUniform1i(uECompScratch_, 1);
        glUniform1f(uECompOpacity_, layer.opacity);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        std::swap(curE, nxtE);
    }
    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);
    if (curE != displayEmissiveTex_) {
        blitSingleRect(curE, displayEmissiveTex_, rect);
    }
    dilateSingleTex(displayEmissiveTex_, scratchEmissiveTex_, rect, dilatePasses);
}

std::vector<LayerSummary> GpuPaintPipeline::getLayerSummaries() const {
    std::vector<LayerSummary> list;
    list.reserve(layers_.size());
    for (int i = static_cast<int>(layers_.size()) - 1; i >= 0; --i) {
        LayerSummary s;
        s.id = layers_[i].id;
        s.name = layers_[i].name;
        s.visible = layers_[i].visible;
        s.opacity = layers_[i].opacity;
        s.active = (i == activeLayerIdx_);
        s.blendMode = layers_[i].blendMode;
        list.push_back(std::move(s));
    }
    return list;
}

bool GpuPaintPipeline::addLayer(const std::string& name) {
    if (!ready_ || static_cast<int>(layers_.size()) >= kMaxLayers) return false;
    GpuLayer nl;
    nl.id = nextLayerId_++;
    nl.name = name.empty() ? ("Layer " + std::to_string(nl.id - 1)) : name;
    nl.visible = true;
    nl.opacity = 1.0f;
    std::vector<uint8_t> zero(static_cast<size_t>(width_) * height_ * 4u, 0u);
    nl.texColor = createRgba8Tex(width_, height_, zero.data());
    nl.texMat = createRgba8Tex(width_, height_, zero.data());

    size_t pos = static_cast<size_t>(std::clamp(activeLayerIdx_ + 1, 0, static_cast<int>(layers_.size())));
    GpuUndoRecord rec;
    rec.kind = GpuUndoRecord::Kind::LayerAdd;
    rec.layerId = nl.id;
    rec.layerPos = pos;
    rec.layerName = nl.name;
    layers_.insert(layers_.begin() + static_cast<ptrdiff_t>(pos), std::move(nl));
    activeLayerIdx_ = static_cast<int>(pos);
    pushUndo(std::move(rec));
    return true;
}

bool GpuPaintPipeline::deleteLayer(uint32_t id) {
    if (!ready_ || layers_.size() <= 1) return false;
    int idx = findLayerIndex(id);
    if (idx < 0) return false;

    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    GpuUndoRecord rec;
    rec.kind = GpuUndoRecord::Kind::LayerDelete;
    rec.layerId = id;
    rec.layerPos = static_cast<size_t>(idx);
    rec.layerName = layers_[idx].name;
    rec.layerVisible = layers_[idx].visible;
    rec.layerOpacity = layers_[idx].opacity;
    readTexRect(layers_[idx].texColor, full, rec.fullColorBytes);
    readTexRect(layers_[idx].texMat, full, rec.fullMatBytes);

    glDeleteTextures(1, &layers_[idx].texColor);
    glDeleteTextures(1, &layers_[idx].texMat);
    if (layers_[idx].texHeight) glDeleteTextures(1, &layers_[idx].texHeight);
    if (layers_[idx].texEmissive) glDeleteTextures(1, &layers_[idx].texEmissive);
    layers_.erase(layers_.begin() + idx);
    if (activeLayerIdx_ >= static_cast<int>(layers_.size())) {
        activeLayerIdx_ = static_cast<int>(layers_.size()) - 1;
    }
    pushUndo(std::move(rec));
    compositeFull(true);
    return true;
}

bool GpuPaintPipeline::setLayerVisible(uint32_t id, bool visible) {
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    if (layers_[idx].visible == visible) return true;
    layers_[idx].visible = visible;
    compositeFull(true);
    return true;
}

bool GpuPaintPipeline::setLayerOpacity(uint32_t id, float opacity) {
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    layers_[idx].opacity = clampf(opacity, 0.0f, 1.0f);
    compositeFull(true);
    return true;
}

bool GpuPaintPipeline::setActiveLayer(uint32_t id) {
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    activeLayerIdx_ = idx;
    return true;
}

bool GpuPaintPipeline::setLayerBlendMode(uint32_t id, int mode) {
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    int m = std::clamp(mode, 0, 4);
    if (layers_[idx].blendMode == m) return true;
    layers_[idx].blendMode = m;
    compositeFull(true);
    return true;
}

bool GpuPaintPipeline::moveLayer(uint32_t id, int delta) {
    int idx = findLayerIndex(id);
    if (idx < 0 || delta == 0) return false;
    int target = std::clamp(idx + delta, 0, static_cast<int>(layers_.size()) - 1);
    if (target == idx) return false;
    std::swap(layers_[idx], layers_[target]);
    if (activeLayerIdx_ == idx) activeLayerIdx_ = target;
    else if (activeLayerIdx_ == target) activeLayerIdx_ = idx;
    compositeFull(true);
    return true;
}

bool GpuPaintPipeline::duplicateLayer(uint32_t id) {
    if (!ready_ || static_cast<int>(layers_.size()) >= kMaxLayers) return false;
    int idx = findLayerIndex(id);
    if (idx < 0) return false;
    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    GpuLayer nl;
    nl.id = nextLayerId_++;
    nl.name = layers_[idx].name + " Copy";
    nl.visible = layers_[idx].visible;
    nl.opacity = layers_[idx].opacity;
    nl.blendMode = layers_[idx].blendMode;
    nl.texColor = createRgba8Tex(width_, height_, nullptr, false);
    nl.texMat = createRgba8Tex(width_, height_, nullptr, false);
    blitPairRect(layers_[idx].texColor, layers_[idx].texMat, nl.texColor, nl.texMat, full);
    if (layers_[idx].texHeight) {
        nl.texHeight = createRgba8Tex(width_, height_, nullptr, false);
        blitSingleRect(layers_[idx].texHeight, nl.texHeight, full);
    }
    if (layers_[idx].texEmissive) {
        nl.texEmissive = createRgba8Tex(width_, height_, nullptr, false);
        blitSingleRect(layers_[idx].texEmissive, nl.texEmissive, full);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    int pos = idx + 1;
    layers_.insert(layers_.begin() + pos, std::move(nl));
    activeLayerIdx_ = pos;
    compositeFull(true);
    return true;
}

bool GpuPaintPipeline::mergeLayerDown(uint32_t id) {
    if (!ready_ || layers_.size() <= 1) return false;
    int idx = findLayerIndex(id);
    if (idx <= 0) return false; // cannot merge bottom-most layer down

    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    GpuLayer& lower = layers_[idx - 1];
    GpuLayer& upper = layers_[idx];

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    blitPairRect(lower.texColor, lower.texMat, scratchColorTex_, scratchMatTex_, full);
    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, lower.texColor, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, lower.texMat, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    const GLenum bufs[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, bufs);
    glViewport(0, 0, width_, height_);
    glUseProgram(compositeProgram_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, upper.texColor);
    glUniform1i(uCompLayerColor_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, upper.texMat);
    glUniform1i(uCompLayerMat_, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, scratchColorTex_);
    glUniform1i(uCompScratchBase_, 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, scratchMatTex_);
    glUniform1i(uCompScratchMR_, 3);
    glUniform1f(uCompOpacity_, upper.visible ? upper.opacity : 0.0f);
    glUniform1i(uCompBlendMode_, upper.blendMode);
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glDeleteTextures(1, &upper.texColor);
    glDeleteTextures(1, &upper.texMat);
    if (upper.texHeight) glDeleteTextures(1, &upper.texHeight);
    if (upper.texEmissive) glDeleteTextures(1, &upper.texEmissive);
    layers_.erase(layers_.begin() + idx);
    activeLayerIdx_ = idx - 1;
    compositeFull(true);
    return true;
}

void GpuPaintPipeline::setPartMaskTriangles(GLuint meshVbo, const std::vector<uint32_t>& indices) {
    if (!ready_ || width_ <= 0 || height_ <= 0) return;
    if (indices.empty() || !meshVbo) {
        clearPartMask();
        return;
    }
    if (!partMaskTex_) partMaskTex_ = createR8Tex(width_, height_);

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, partMaskTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    const GLenum buf = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &buf);
    glViewport(0, 0, width_, height_);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(maskProgram_);
    GLsizei count = 0;
    bindDabGeometry(meshVbo, 0, 0, indices, count);
    glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    partMaskActive_ = true;
}

void GpuPaintPipeline::clearPartMask() {
    partMaskActive_ = false;
}

void GpuPaintPipeline::uploadBakedAoCurvFromVertices(const PaintMesh& mesh, const std::vector<float>& aoCurv2f) {
    if (!ready_ || width_ <= 0 || height_ <= 0 || mesh.indices.empty() || aoCurv2f.size() < mesh.vertices.size() * 2u) return;
    if (!bakedAoCurvTex_) bakedAoCurvTex_ = createRgba8Tex(width_, height_, nullptr, false);

    // Pack (uv.x, uv.y, ao, curv) per vertex
    std::vector<float> buf(mesh.vertices.size() * 4u);
    for (size_t i = 0; i < mesh.vertices.size(); ++i) {
        buf[i * 4u + 0u] = mesh.vertices[i].uv.x;
        buf[i * 4u + 1u] = mesh.vertices[i].uv.y;
        buf[i * 4u + 2u] = aoCurv2f[i * 2u + 0u];
        buf[i * 4u + 3u] = aoCurv2f[i * 2u + 1u];
    }

    GLuint vao = 0, vbo = 0, ibo = 0;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ibo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(buf.size() * sizeof(float)), buf.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(uint32_t)), mesh.indices.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));

    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);

    glBindFramebuffer(GL_FRAMEBUFFER, fboWork_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bakedAoCurvTex_, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, 0, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, 0, 0);
    const GLenum db = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &db);
    glViewport(0, 0, width_, height_);
    glClearColor(1.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(bakeRasterProgram_);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()), GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glDeleteBuffers(1, &ibo);
    glDeleteBuffers(1, &vbo);
    glDeleteVertexArrays(1, &vao);
    hasBakedAoCurv_ = true;
}

void GpuPaintPipeline::pushUndo(GpuUndoRecord&& rec) {
    redoStack_.clear();
    undoStack_.push_back(std::move(rec));
    if (undoStack_.size() > kMaxUndoSteps) {
        undoStack_.erase(undoStack_.begin());
    }
}

bool GpuPaintPipeline::undo() {
    if (!ready_ || undoStack_.empty()) return false;
    GpuUndoRecord rec = std::move(undoStack_.back());
    undoStack_.pop_back();

    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    if (rec.kind == GpuUndoRecord::Kind::StrokeRect) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            writeTexRect(layers_[idx].texColor, rec.before.rect, rec.before.colorBytes);
            writeTexRect(layers_[idx].texMat, rec.before.rect, rec.before.matBytes);
            if (rec.before.hadHeight && layers_[idx].texHeight && !rec.before.heightBytes.empty()) {
                writeTexRect(layers_[idx].texHeight, rec.before.rect, rec.before.heightBytes);
            }
            if (rec.before.hadEmissive && layers_[idx].texEmissive && !rec.before.emissiveBytes.empty()) {
                writeTexRect(layers_[idx].texEmissive, rec.before.rect, rec.before.emissiveBytes);
            }
            compositeDirtyRect(rec.before.rect, DilationMode::FullWithMip);
        }
    } else if (rec.kind == GpuUndoRecord::Kind::LayerAdd) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            rec.layerName = layers_[idx].name;
            rec.layerVisible = layers_[idx].visible;
            rec.layerOpacity = layers_[idx].opacity;
            readTexRect(layers_[idx].texColor, full, rec.fullColorBytes);
            readTexRect(layers_[idx].texMat, full, rec.fullMatBytes);
            glDeleteTextures(1, &layers_[idx].texColor);
            glDeleteTextures(1, &layers_[idx].texMat);
            layers_.erase(layers_.begin() + idx);
            activeLayerIdx_ = std::clamp(activeLayerIdx_, 0, static_cast<int>(layers_.size()) - 1);
            compositeFull(true);
        }
    } else if (rec.kind == GpuUndoRecord::Kind::LayerDelete) {
        GpuLayer nl;
        nl.id = rec.layerId;
        nl.name = rec.layerName;
        nl.visible = rec.layerVisible;
        nl.opacity = rec.layerOpacity;
        nl.texColor = createRgba8Tex(width_, height_, rec.fullColorBytes.data());
        nl.texMat = createRgba8Tex(width_, height_, rec.fullMatBytes.data());
        size_t pos = std::min(rec.layerPos, layers_.size());
        layers_.insert(layers_.begin() + static_cast<ptrdiff_t>(pos), std::move(nl));
        activeLayerIdx_ = static_cast<int>(pos);
        compositeFull(true);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    redoStack_.push_back(std::move(rec));
    return true;
}

bool GpuPaintPipeline::redo() {
    if (!ready_ || redoStack_.empty()) return false;
    GpuUndoRecord rec = std::move(redoStack_.back());
    redoStack_.pop_back();

    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    if (rec.kind == GpuUndoRecord::Kind::StrokeRect) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            writeTexRect(layers_[idx].texColor, rec.after.rect, rec.after.colorBytes);
            writeTexRect(layers_[idx].texMat, rec.after.rect, rec.after.matBytes);
            if (rec.after.hadHeight && layers_[idx].texHeight && !rec.after.heightBytes.empty()) {
                writeTexRect(layers_[idx].texHeight, rec.after.rect, rec.after.heightBytes);
            }
            if (rec.after.hadEmissive && layers_[idx].texEmissive && !rec.after.emissiveBytes.empty()) {
                writeTexRect(layers_[idx].texEmissive, rec.after.rect, rec.after.emissiveBytes);
            }
            compositeDirtyRect(rec.after.rect, DilationMode::FullWithMip);
        }
    } else if (rec.kind == GpuUndoRecord::Kind::LayerAdd) {
        GpuLayer nl;
        nl.id = rec.layerId;
        nl.name = rec.layerName;
        nl.visible = rec.layerVisible;
        nl.opacity = rec.layerOpacity;
        nl.texColor = createRgba8Tex(width_, height_, rec.fullColorBytes.data());
        nl.texMat = createRgba8Tex(width_, height_, rec.fullMatBytes.data());
        size_t pos = std::min(rec.layerPos, layers_.size());
        layers_.insert(layers_.begin() + static_cast<ptrdiff_t>(pos), std::move(nl));
        activeLayerIdx_ = static_cast<int>(pos);
        compositeFull(true);
    } else if (rec.kind == GpuUndoRecord::Kind::LayerDelete) {
        int idx = findLayerIndex(rec.layerId);
        if (idx >= 0) {
            glDeleteTextures(1, &layers_[idx].texColor);
            glDeleteTextures(1, &layers_[idx].texMat);
            layers_.erase(layers_.begin() + idx);
            activeLayerIdx_ = std::clamp(activeLayerIdx_, 0, static_cast<int>(layers_.size()) - 1);
            compositeFull(true);
        }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    undoStack_.push_back(std::move(rec));
    return true;
}

bool GpuPaintPipeline::readPixel(int x, int y, float& outR, float& outG, float& outB, float& outRough, float& outMetal) {
    if (!ready_ || width_ <= 0 || height_ <= 0) return false;
    int cx = std::clamp(x, 0, width_ - 1);
    int cy = std::clamp(y, 0, height_ - 1);
    uint8_t rgbaC[4] = {0, 0, 0, 255};
    uint8_t rgbaM[4] = {255, 128, 0, 255};

    glBindFramebuffer(GL_READ_FRAMEBUFFER, fboRead_);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);

    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, displayBaseColorTex_, 0);
    glReadPixels(cx, cy, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgbaC);

    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, displayMetalRoughTex_, 0);
    glReadPixels(cx, cy, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgbaM);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    outR = rgbaC[0] / 255.0f;
    outG = rgbaC[1] / 255.0f;
    outB = rgbaC[2] / 255.0f;
    outRough = rgbaM[1] / 255.0f;
    outMetal = rgbaM[2] / 255.0f;
    return true;
}

bool GpuPaintPipeline::readCompositeBuffers(std::vector<uint8_t>& outBaseColorRgba, std::vector<uint8_t>& outMetalRoughRgba) {
    if (!ready_ || width_ <= 0 || height_ <= 0) return false;
    ensureDilated();

    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    readTexRect(displayBaseColorTex_, full, outBaseColorRgba);
    readTexRect(displayMetalRoughTex_, full, outMetalRoughRgba);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

bool GpuPaintPipeline::readNormalBuffer(std::vector<uint8_t>& outNormalRgba) {
    if (!ready_ || !hasAnyNormalData()) return false;
    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);
    readTexRect(displayNormalTex_, full, outNormalRgba);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

bool GpuPaintPipeline::readEmissiveBuffer(std::vector<uint8_t>& outEmissiveRgba) {
    if (!ready_ || !hasAnyEmissiveLayer()) return false;
    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);
    readTexRect(displayEmissiveTex_, full, outEmissiveRgba);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

bool GpuPaintPipeline::readAllLayers(
    std::vector<GpuLayerDump>& outLayers,
    int& outW,
    int& outH,
    uint32_t& outActiveLayerId
) {
    outLayers.clear();
    if (!ready_ || width_ <= 0 || height_ <= 0 || layers_.empty()) return false;
    outW = width_;
    outH = height_;
    outActiveLayerId = layers_[activeLayerIdx_].id;

    DirtyRect full;
    full.expand(0, 0, width_, height_);
    full.expand(width_ - 1, height_ - 1, width_, height_);

    outLayers.reserve(layers_.size());
    for (const auto& l : layers_) {
        GpuLayerDump d;
        d.id = l.id;
        d.name = l.name;
        d.visible = l.visible;
        d.opacity = l.opacity;
        d.blendMode = l.blendMode;
        readTexRect(l.texColor, full, d.colorRgba);
        readTexRect(l.texMat, full, d.matRgba);
        outLayers.push_back(std::move(d));
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return true;
}

void GpuPaintPipeline::beginRestoreLayers(int w, int h) {
    if (!ready_) return;
    releaseCanvasResources();
    width_ = w;
    height_ = h;
    nextLayerId_ = 1;
    activeLayerIdx_ = 0;

    scratchColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    scratchMatTex_ = createRgba8Tex(width_, height_, nullptr, false);
    compBaseColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    compMetalRoughTex_ = createRgba8Tex(width_, height_, nullptr, false);
    displayBaseColorTex_ = createRgba8Tex(width_, height_, nullptr, true);
    displayMetalRoughTex_ = createRgba8Tex(width_, height_, nullptr, true);
    backupColorTex_ = createRgba8Tex(width_, height_, nullptr, false);
    backupMatTex_ = createRgba8Tex(width_, height_, nullptr, false);
    uvMaskTex_ = createR8Tex(width_, height_);
    dilMaskA_ = createR8Tex(width_, height_);
    dilMaskB_ = createR8Tex(width_, height_);
}

void GpuPaintPipeline::appendRestoredLayer(
    uint32_t id,
    const std::string& name,
    bool visible,
    float opacity,
    const uint8_t* colorRgba,
    const uint8_t* roughRgba,
    const uint8_t* metalRgba
) {
    if (!ready_ || width_ <= 0 || height_ <= 0) return;
    const size_t pxCount = static_cast<size_t>(width_) * static_cast<size_t>(height_);

    std::vector<uint8_t> packedMat(pxCount * 4u, 0u);
    for (size_t i = 0; i < pxCount; ++i) {
        if (roughRgba) {
            packedMat[i * 4u + 0u] = roughRgba[i * 4u + 0u];
            packedMat[i * 4u + 1u] = roughRgba[i * 4u + 3u];
        }
        if (metalRgba) {
            packedMat[i * 4u + 2u] = metalRgba[i * 4u + 0u];
            packedMat[i * 4u + 3u] = metalRgba[i * 4u + 3u];
        }
    }

    GpuLayer gl;
    gl.id = id;
    gl.name = name;
    gl.visible = visible;
    gl.opacity = clampf(opacity, 0.0f, 1.0f);
    nextLayerId_ = std::max(nextLayerId_, id + 1u);

    gl.texColor = createRgba8Tex(width_, height_, colorRgba, false);
    gl.texMat = createRgba8Tex(width_, height_, packedMat.data(), false);
    layers_.push_back(std::move(gl));
}

void GpuPaintPipeline::finishRestoreLayers(uint32_t activeLayerId, GLuint meshVao, GLsizei indexCount) {
    if (!ready_ || layers_.empty()) return;
    int idx = findLayerIndex(activeLayerId);
    activeLayerIdx_ = (idx >= 0) ? idx : static_cast<int>(layers_.size()) - 1;
    buildGpuUvMask(meshVao, indexCount);
}

} // namespace kp
