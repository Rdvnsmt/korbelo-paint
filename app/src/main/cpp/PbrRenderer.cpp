#include "PbrRenderer.h"

#include <android/log.h>
#include <cmath>
#include <cstring>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "KorbeloPaint", __VA_ARGS__)

namespace kp {

namespace {

constexpr const char* kPbrVertShader = R"(#version 300 es
precision highp float;

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;

uniform mat4 uMvp;

out vec3 vWorldPos;
out vec3 vWorldNormal;
out vec2 vUv;

void main() {
    vWorldPos = aPos;
    vWorldNormal = aNormal;
    vUv = aUv;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

constexpr const char* kPbrFragShader = R"(#version 300 es
precision highp float;

in vec3 vWorldPos;
in vec3 vWorldNormal;
in vec2 vUv;

uniform vec3 uEyePos;
uniform vec2 uEnvRotCS; // (cos(angle), sin(angle))
uniform float uExposure;
uniform int uViewMode; // 0=PBR, 1=BaseColor, 2=Roughness, 3=Metallic, 4=Normal, 5=Emissive
uniform int uEnvPreset; // 0=Studio, 1=Daylight, 2=Sunset, 3=DarkRim
uniform int uShowPartMask;
uniform sampler2D uBaseColorMap;
uniform sampler2D uMetalRoughMap;
uniform sampler2D uNormalMap;
uniform sampler2D uEmissiveMap;
uniform sampler2D uPartMaskMap;

out vec4 fragColor;

const float PI = 3.14159265359;

vec3 rotateY(vec3 v, vec2 cs) {
    return vec3(cs.x * v.x + cs.y * v.z, v.y, -cs.y * v.x + cs.x * v.z);
}

vec3 rotateYInv(vec3 v, vec2 cs) {
    return vec3(cs.x * v.x - cs.y * v.z, v.y, cs.y * v.x + cs.x * v.z);
}

// High-contrast analytic studio HDRI with 4 presets
vec3 sampleStudioEnv(vec3 dir, float roughness, int preset) {
    vec3 d = normalize(dir);
    float blur = roughness * roughness;
    float h = d.y * 0.5 + 0.5;
    float sharpness = mix(0.012, 0.40, blur);

    vec3 floorCol = vec3(0.035, 0.038, 0.046);
    vec3 wallCol = vec3(0.11, 0.12, 0.145);
    vec3 ceilingCol = vec3(0.18, 0.20, 0.25);
    vec3 keyCol = vec3(4.8, 4.7, 4.5);
    vec3 rimCol = vec3(3.6, 3.05, 2.35);
    vec3 fillCol = vec3(2.4, 2.95, 3.75);
    vec3 bandCol = vec3(2.1, 2.15, 2.25);

    if (preset == 1) { // Daylight
        floorCol = vec3(0.09, 0.095, 0.085);
        wallCol = vec3(0.32, 0.40, 0.52);
        ceilingCol = vec3(0.45, 0.62, 0.90);
        keyCol = vec3(5.6, 5.4, 4.8);
        rimCol = vec3(1.8, 2.2, 2.8);
        fillCol = vec3(2.0, 2.4, 3.1);
        bandCol = vec3(2.6, 2.8, 3.1);
    } else if (preset == 2) { // Sunset
        floorCol = vec3(0.06, 0.035, 0.03);
        wallCol = vec3(0.28, 0.14, 0.10);
        ceilingCol = vec3(0.16, 0.12, 0.26);
        keyCol = vec3(5.8, 2.9, 1.35);
        rimCol = vec3(4.2, 1.9, 1.2);
        fillCol = vec3(1.1, 1.4, 2.8);
        bandCol = vec3(3.4, 1.85, 1.0);
    } else if (preset == 3) { // DarkRim
        floorCol = vec3(0.015, 0.017, 0.022);
        wallCol = vec3(0.04, 0.045, 0.06);
        ceilingCol = vec3(0.07, 0.08, 0.11);
        keyCol = vec3(1.8, 1.9, 2.2);
        rimCol = vec3(4.8, 3.9, 2.8);
        fillCol = vec3(2.2, 3.8, 5.2);
        bandCol = vec3(1.4, 1.6, 2.0);
    }

    vec3 env = mix(floorCol, wallCol, smoothstep(0.0, 0.45, h));
    env = mix(env, ceilingCol, smoothstep(0.45, 1.0, h));

    const vec3 keyDir = vec3(0.324043, 0.870866, 0.364549);
    float keyPanel = smoothstep(0.75 - sharpness, 0.90 + sharpness * 0.12, dot(d, keyDir));
    env += keyCol * keyPanel * mix(1.0, 0.28, roughness);

    const vec3 rimDir = vec3(-0.896581, 0.278936, 0.338708);
    float rimPanel = smoothstep(0.76 - sharpness, 0.92 + sharpness * 0.12, dot(d, rimDir));
    env += rimCol * rimPanel * mix(1.0, 0.32, roughness);

    const vec3 fillDir = vec3(0.876876, 0.239148, -0.418509);
    float fillPanel = smoothstep(0.72 - sharpness, 0.90 + sharpness * 0.12, dot(d, fillDir));
    env += fillCol * fillPanel * mix(1.0, 0.34, roughness);

    float band = exp(-abs(d.y - 0.10) * mix(18.0, 2.8, roughness));
    env += bandCol * band * mix(1.0, 0.22, roughness);

    float darkBand = exp(-abs(d.y + 0.12) * mix(14.0, 3.0, roughness));
    env *= mix(1.0, 0.35, darkBand * (1.0 - roughness * 0.7));

    return env;
}

vec3 perturbNormal(vec3 N, vec3 p, vec2 uv, vec3 mapN) {
    vec3 dp1 = dFdx(p);
    vec3 dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invMax = inversesqrt(max(max(dot(T, T), dot(B, B)), 1e-8));
    mat3 TBN = mat3(T * invMax, B * invMax, N);
    return normalize(TBN * mapN);
}

float distributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float denom = NdotH * NdotH * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-5);
}

float geometrySchlickGGX(float NdotV, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-5);
}

float geometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    return geometrySchlickGGX(max(dot(N, V), 0.0), roughness) *
           geometrySchlickGGX(max(dot(N, L), 0.0), roughness);
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    float f = clamp(1.0 - cosTheta, 0.0, 1.0);
    float f2 = f * f;
    float f5 = f2 * f2 * f;
    return F0 + (1.0 - F0) * f5;
}

vec3 fresnelSchlickRoughness(float cosTheta, vec3 F0, float roughness) {
    float f = clamp(1.0 - cosTheta, 0.0, 1.0);
    float f2 = f * f;
    float f5 = f2 * f2 * f;
    return F0 + (max(vec3(1.0 - roughness), F0) - F0) * f5;
}

vec3 acesToneMap(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

vec3 evalDirLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float roughness, float metallic, vec3 F0) {
    vec3 H = normalize(V + L);
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);

    float D = distributionGGX(N, H, roughness);
    float G = geometrySmith(N, V, L, roughness);
    vec3 F = fresnelSchlick(max(dot(H, V), 0.0), F0);

    vec3 numerator = D * G * F;
    float denom = 4.0 * max(dot(N, V), 0.0) * NdotL + 0.0001;
    vec3 specular = numerator / denom;

    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / PI + specular) * radiance * NdotL;
}

void main() {
    vec3 baseSrgb = texture(uBaseColorMap, vUv).rgb;
    vec2 mr = texture(uMetalRoughMap, vUv).gb;
    vec3 normSample = texture(uNormalMap, vUv).rgb;
    vec3 emissiveSrgb = texture(uEmissiveMap, vUv).rgb;
    float roughness = clamp(mr.x, 0.04, 1.0);
    float metallic = clamp(mr.y, 0.0, 1.0);

    if (uViewMode == 1) {
        fragColor = vec4(baseSrgb, 1.0);
        return;
    } else if (uViewMode == 2) {
        fragColor = vec4(vec3(roughness), 1.0);
        return;
    } else if (uViewMode == 3) {
        fragColor = vec4(vec3(metallic), 1.0);
        return;
    } else if (uViewMode == 4) {
        fragColor = vec4(normSample, 1.0);
        return;
    } else if (uViewMode == 5) {
        fragColor = vec4(emissiveSrgb, 1.0);
        return;
    }

    vec3 albedo = pow(clamp(baseSrgb, 0.0, 1.0), vec3(2.2));
    vec3 N = normalize(vWorldNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 mapN = normSample * 2.0 - 1.0;
    if (length(mapN.xy) > 0.015) {
        N = perturbNormal(N, vWorldPos, vUv, mapN);
    }
    vec3 V = normalize(uEyePos - vWorldPos);
    vec3 R = reflect(-V, N);

    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // Direct studio lights rotated with environment
    vec3 L0 = normalize(rotateY(vec3(0.55, 0.72, 0.42), uEnvRotCS));
    vec3 L1 = normalize(rotateY(vec3(-0.68, 0.35, -0.64), uEnvRotCS));
    vec3 l0Col = (uEnvPreset == 2) ? vec3(3.2, 1.75, 0.95) : ((uEnvPreset == 1) ? vec3(2.9, 2.8, 2.55) : ((uEnvPreset == 3) ? vec3(1.1, 1.15, 1.35) : vec3(2.4, 2.36, 2.28)));
    vec3 l1Col = (uEnvPreset == 2) ? vec3(0.75, 0.85, 1.55) : ((uEnvPreset == 3) ? vec3(1.4, 1.9, 2.6) : vec3(0.95, 1.08, 1.28));
    vec3 Lo = evalDirLight(N, V, L0, l0Col, albedo, roughness, metallic, F0);
    Lo += evalDirLight(N, V, L1, l1Col, albedo, roughness, metallic, F0);

    // Rotatable analytic studio IBL
    vec3 Nrot = rotateYInv(N, uEnvRotCS);
    vec3 Rrot = rotateYInv(R, uEnvRotCS);
    vec3 F = fresnelSchlickRoughness(max(dot(N, V), 0.0), F0, roughness);
    vec3 kD = (vec3(1.0) - F) * (1.0 - metallic);

    vec3 irradiance = sampleStudioEnv(Nrot, 1.0, uEnvPreset);
    vec3 diffuseIBL = irradiance * albedo * kD * 0.58;

    vec3 prefiltered = sampleStudioEnv(Rrot, roughness, uEnvPreset);
    float envBRDFApprox = mix(1.0, 0.28, roughness * roughness);
    vec3 specIBL = prefiltered * F * envBRDFApprox * mix(1.0, 1.32, metallic);

    vec3 emissiveLin = pow(clamp(emissiveSrgb, 0.0, 1.0), vec3(2.2)) * 2.2;
    vec3 color = (diffuseIBL + specIBL + Lo) * uExposure + emissiveLin;
    if (uShowPartMask != 0) {
        float pm = texture(uPartMaskMap, vUv).r;
        color *= mix(0.45, 1.0, pm);
    }
    color = acesToneMap(color);
    color = pow(color, vec3(1.0 / 2.2));
    fragColor = vec4(color, 1.0);
}
)";

constexpr const char* kLineVertShader = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
uniform mat4 uMvp;
void main() {
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

constexpr const char* kLineFragShader = R"(#version 300 es
precision highp float;
uniform vec4 uColor;
out vec4 fragColor;
void main() {
    fragColor = uColor;
}
)";

constexpr const char* kUvQuadVertShader = R"(#version 300 es
precision highp float;
out vec2 vUv;
void main() {
    vec2 p = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                  (gl_VertexID == 2) ? 3.0 : -1.0);
    vUv = p * 0.5 + 0.5;
    gl_Position = vec4(p, 0.0, 1.0);
}
)";

constexpr const char* kUvQuadFragShader = R"(#version 300 es
precision highp float;
in vec2 vUv;
uniform sampler2D uTex;
out vec4 fragColor;
void main() {
    fragColor = vec4(texture(uTex, vUv).rgb, 1.0);
}
)";

constexpr const char* kUvWireVertShader = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aUv;
void main() {
    gl_Position = vec4(aUv.x * 2.0 - 1.0, aUv.y * 2.0 - 1.0, 0.0, 1.0);
}
)";

} // namespace

GLuint PbrRenderer::compileShader(GLenum type, const char* src) {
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

GLuint PbrRenderer::linkProgram(const char* vs, const char* fs) {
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

bool PbrRenderer::init() {
    pbrProgram_ = linkProgram(kPbrVertShader, kPbrFragShader);
    lineProgram_ = linkProgram(kLineVertShader, kLineFragShader);
    uvQuadProgram_ = linkProgram(kUvQuadVertShader, kUvQuadFragShader);
    uvWireProgram_ = linkProgram(kUvWireVertShader, kLineFragShader);
    if (!pbrProgram_ || !lineProgram_ || !uvQuadProgram_ || !uvWireProgram_) return false;

    uMvp_ = glGetUniformLocation(pbrProgram_, "uMvp");
    uEyePos_ = glGetUniformLocation(pbrProgram_, "uEyePos");
    uEnvRotCS_ = glGetUniformLocation(pbrProgram_, "uEnvRotCS");
    uExposure_ = glGetUniformLocation(pbrProgram_, "uExposure");
    uViewMode_ = glGetUniformLocation(pbrProgram_, "uViewMode");
    uBaseColorMap_ = glGetUniformLocation(pbrProgram_, "uBaseColorMap");
    uMetalRoughMap_ = glGetUniformLocation(pbrProgram_, "uMetalRoughMap");
    uEnvPreset_ = glGetUniformLocation(pbrProgram_, "uEnvPreset");
    uNormalMap_ = glGetUniformLocation(pbrProgram_, "uNormalMap");
    uEmissiveMap_ = glGetUniformLocation(pbrProgram_, "uEmissiveMap");
    uPartMaskMap_ = glGetUniformLocation(pbrProgram_, "uPartMaskMap");
    uShowPartMask_ = glGetUniformLocation(pbrProgram_, "uShowPartMask");

    uLineMvp_ = glGetUniformLocation(lineProgram_, "uMvp");
    uLineColor_ = glGetUniformLocation(lineProgram_, "uColor");
    uUvQuadTex_ = glGetUniformLocation(uvQuadProgram_, "uTex");
    uUvWireColor_ = glGetUniformLocation(uvWireProgram_, "uColor");

    glGenVertexArrays(1, &uvQuadVao_);
    glGenVertexArrays(1, &uvWireVao_);
    glGenBuffers(1, &uvWireVbo_);

    glGenVertexArrays(1, &meshVao_);
    glGenBuffers(1, &meshVbo_);
    glGenBuffers(1, &meshIbo_);

    glGenTextures(1, &texBaseColor_);
    glGenTextures(1, &texMetalRough_);

    for (GLuint tex : {texBaseColor_, texMetalRough_}) {
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }

    auto make1x1 = [](GLuint& t, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        uint8_t px[4] = {r, g, b, a};
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    };
    make1x1(defaultNormalTex_, 128, 128, 255, 255);
    make1x1(defaultEmissiveTex_, 0, 0, 0, 255);
    make1x1(defaultMaskTex_, 255, 255, 255, 255);

    glGenVertexArrays(1, &cursorVao_);
    glGenBuffers(1, &cursorVbo_);
    glBindVertexArray(cursorVao_);
    glBindBuffer(GL_ARRAY_BUFFER, cursorVbo_);
    glBufferData(GL_ARRAY_BUFFER, 48 * 3 * sizeof(float), nullptr, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), nullptr);
    glBindVertexArray(0);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    return true;
}

void PbrRenderer::destroy() {
    if (pbrProgram_) { glDeleteProgram(pbrProgram_); pbrProgram_ = 0; }
    if (lineProgram_) { glDeleteProgram(lineProgram_); lineProgram_ = 0; }
    if (uvQuadProgram_) { glDeleteProgram(uvQuadProgram_); uvQuadProgram_ = 0; }
    if (uvWireProgram_) { glDeleteProgram(uvWireProgram_); uvWireProgram_ = 0; }
    if (uvQuadVao_) { glDeleteVertexArrays(1, &uvQuadVao_); uvQuadVao_ = 0; }
    if (uvWireVao_) { glDeleteVertexArrays(1, &uvWireVao_); uvWireVao_ = 0; }
    if (uvWireVbo_) { glDeleteBuffers(1, &uvWireVbo_); uvWireVbo_ = 0; }
    if (meshVao_) { glDeleteVertexArrays(1, &meshVao_); meshVao_ = 0; }
    if (meshVbo_) { glDeleteBuffers(1, &meshVbo_); meshVbo_ = 0; }
    if (meshIbo_) { glDeleteBuffers(1, &meshIbo_); meshIbo_ = 0; }
    if (texBaseColor_) { glDeleteTextures(1, &texBaseColor_); texBaseColor_ = 0; }
    if (texMetalRough_) { glDeleteTextures(1, &texMetalRough_); texMetalRough_ = 0; }
    if (defaultNormalTex_) { glDeleteTextures(1, &defaultNormalTex_); defaultNormalTex_ = 0; }
    if (defaultEmissiveTex_) { glDeleteTextures(1, &defaultEmissiveTex_); defaultEmissiveTex_ = 0; }
    if (defaultMaskTex_) { glDeleteTextures(1, &defaultMaskTex_); defaultMaskTex_ = 0; }
    if (cursorVao_) { glDeleteVertexArrays(1, &cursorVao_); cursorVao_ = 0; }
    if (cursorVbo_) { glDeleteBuffers(1, &cursorVbo_); cursorVbo_ = 0; }
}

void PbrRenderer::uploadMesh(const PaintMesh& mesh) {
    if (!meshVao_) return;
    // Interleaved: pos(3), normal(3), uv(2) = 8 floats
    std::vector<float> interleaved;
    interleaved.reserve(mesh.vertices.size() * 8);
    for (const auto& v : mesh.vertices) {
        interleaved.push_back(v.pos.x);
        interleaved.push_back(v.pos.y);
        interleaved.push_back(v.pos.z);
        interleaved.push_back(v.normal.x);
        interleaved.push_back(v.normal.y);
        interleaved.push_back(v.normal.z);
        interleaved.push_back(v.uv.x);
        interleaved.push_back(v.uv.y);
    }

    glBindVertexArray(meshVao_);
    glBindBuffer(GL_ARRAY_BUFFER, meshVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(interleaved.size() * sizeof(float)), interleaved.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, meshIbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(uint32_t)), mesh.indices.data(), GL_STATIC_DRAW);

    constexpr GLsizei stride = 8 * sizeof(float);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    glBindVertexArray(0);

    indexCount_ = static_cast<GLsizei>(mesh.indices.size());

    // Build 2D UV wireframe + [0,1] border frame for UV inspection view
    if (uvWireVao_ && uvWireVbo_) {
        std::vector<float> uvLines;
        uvLines.reserve(mesh.indices.size() * 4u + 16u);
        const size_t triCount = mesh.indices.size() / 3u;
        for (size_t ti = 0; ti < triCount; ++ti) {
            const Vec2& a = mesh.vertices[mesh.indices[ti * 3 + 0]].uv;
            const Vec2& b = mesh.vertices[mesh.indices[ti * 3 + 1]].uv;
            const Vec2& c = mesh.vertices[mesh.indices[ti * 3 + 2]].uv;
            uvLines.push_back(a.x); uvLines.push_back(a.y);
            uvLines.push_back(b.x); uvLines.push_back(b.y);
            uvLines.push_back(b.x); uvLines.push_back(b.y);
            uvLines.push_back(c.x); uvLines.push_back(c.y);
            uvLines.push_back(c.x); uvLines.push_back(c.y);
            uvLines.push_back(a.x); uvLines.push_back(a.y);
        }
        // Outer [0,1]x[0,1] square border
        const float border[16] = {
            0.0f, 0.0f, 1.0f, 0.0f,
            1.0f, 0.0f, 1.0f, 1.0f,
            1.0f, 1.0f, 0.0f, 1.0f,
            0.0f, 1.0f, 0.0f, 0.0f
        };
        uvLines.insert(uvLines.end(), border, border + 16);

        glBindVertexArray(uvWireVao_);
        glBindBuffer(GL_ARRAY_BUFFER, uvWireVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(uvLines.size() * sizeof(float)), uvLines.data(), GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
        glBindVertexArray(0);
        uvWireVertCount_ = static_cast<GLsizei>(uvLines.size() / 2u);
    }
}

void PbrRenderer::uploadTexturesFull(
    int width,
    int height,
    const std::vector<uint8_t>& baseColorRgba,
    const std::vector<uint8_t>& metalRoughRgba
) {
    if (!texBaseColor_ || !texMetalRough_ || width <= 0 || height <= 0) return;
    texW_ = width;
    texH_ = height;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glBindTexture(GL_TEXTURE_2D, texBaseColor_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, baseColorRgba.data());

    glBindTexture(GL_TEXTURE_2D, texMetalRough_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, metalRoughRgba.data());
}

void PbrRenderer::uploadTexturesSubRect(
    int docWidth,
    const DirtyRect& rect,
    const std::vector<uint8_t>& baseColorRgba,
    const std::vector<uint8_t>& metalRoughRgba
) {
    if (!rect.valid || !texBaseColor_ || !texMetalRough_) return;
    if (docWidth != texW_) {
        uploadTexturesFull(docWidth, texH_, baseColorRgba, metalRoughRgba);
        return;
    }
    int w = rect.width();
    int h = rect.height();
    size_t needed = static_cast<size_t>(w) * h * 4u;
    if (subColorBuf_.size() < needed) subColorBuf_.resize(needed);
    if (subMrBuf_.size() < needed) subMrBuf_.resize(needed);
    for (int row = 0; row < h; ++row) {
        size_t srcOff = (static_cast<size_t>(rect.y0 + row) * docWidth + rect.x0) * 4u;
        size_t dstOff = static_cast<size_t>(row) * w * 4u;
        std::memcpy(&subColorBuf_[dstOff], &baseColorRgba[srcOff], static_cast<size_t>(w) * 4u);
        std::memcpy(&subMrBuf_[dstOff], &metalRoughRgba[srcOff], static_cast<size_t>(w) * 4u);
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, texBaseColor_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x0, rect.y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, subColorBuf_.data());

    glBindTexture(GL_TEXTURE_2D, texMetalRough_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, rect.x0, rect.y0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, subMrBuf_.data());
}

void PbrRenderer::setClearColor(float r, float g, float b) {
    clearR_ = r;
    clearG_ = g;
    clearB_ = b;
}

void PbrRenderer::draw(
    int viewW,
    int viewH,
    const Mat4& viewMat,
    const Mat4& projMat,
    const Vec3& eyePos,
    float envRotationRad,
    float exposure,
    int viewMode,
    bool showCursor,
    const Vec3& cursorPos,
    const Vec3& cursorNormal,
    float cursorRadius,
    GLuint overrideBaseColorTex,
    GLuint overrideMetalRoughTex,
    int envPreset,
    GLuint normalTex,
    GLuint emissiveTex,
    GLuint partMaskTex,
    bool showPartMask
) {
    glViewport(0, 0, viewW, viewH);
    glClearColor(clearR_, clearG_, clearB_, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (!pbrProgram_ || indexCount_ <= 0) return;

    // 2D UV Map + Wireframe Inspection View
    if (viewMode == 6 && uvQuadProgram_ && uvWireProgram_) {
        int sq = std::min(static_cast<int>(viewW * 0.56f), static_cast<int>(viewH * 0.78f));
        sq = std::max(sq, 64);
        int vx = (viewW - sq) / 2;
        int vy = (viewH - sq) / 2 - static_cast<int>(viewH * 0.03f);

        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glViewport(vx, vy, sq, sq);

        glUseProgram(uvQuadProgram_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, overrideBaseColorTex ? overrideBaseColorTex : texBaseColor_);
        glUniform1i(uUvQuadTex_, 0);
        glBindVertexArray(uvQuadVao_);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);

        if (uvWireVertCount_ > 0) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glUseProgram(uvWireProgram_);
            glUniform4f(uUvWireColor_, 1.0f, 1.0f, 1.0f, 0.55f);
            glBindVertexArray(uvWireVao_);
            glDrawArrays(GL_LINES, 0, uvWireVertCount_);
            glBindVertexArray(0);
            glDisable(GL_BLEND);
        }

        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        return;
    }

    Mat4 mvp = projMat * viewMat;

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glUseProgram(pbrProgram_);
    glUniformMatrix4fv(uMvp_, 1, GL_FALSE, mvp.m);
    glUniform3f(uEyePos_, eyePos.x, eyePos.y, eyePos.z);
    glUniform2f(uEnvRotCS_, std::cos(envRotationRad), std::sin(envRotationRad));
    glUniform1f(uExposure_, exposure);
    glUniform1i(uViewMode_, viewMode);
    glUniform1i(uEnvPreset_, envPreset);
    glUniform1i(uShowPartMask_, (showPartMask && partMaskTex) ? 1 : 0);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, overrideBaseColorTex ? overrideBaseColorTex : texBaseColor_);
    glUniform1i(uBaseColorMap_, 0);

    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, overrideMetalRoughTex ? overrideMetalRoughTex : texMetalRough_);
    glUniform1i(uMetalRoughMap_, 1);

    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, normalTex ? normalTex : defaultNormalTex_);
    glUniform1i(uNormalMap_, 2);

    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, emissiveTex ? emissiveTex : defaultEmissiveTex_);
    glUniform1i(uEmissiveMap_, 3);

    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, partMaskTex ? partMaskTex : defaultMaskTex_);
    glUniform1i(uPartMaskMap_, 4);

    glBindVertexArray(meshVao_);
    glDrawElements(GL_TRIANGLES, indexCount_, GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);

    // Draw crisp 3D surface brush cursor ring
    if (showCursor && cursorRadius > 1e-4f && lineProgram_) {
        Vec3 n = normalize(cursorNormal);
        Vec3 upRef = (std::fabs(n.y) < 0.9f) ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f};
        Vec3 t = normalize(cross(upRef, n));
        Vec3 b = normalize(cross(n, t));
        Vec3 center = cursorPos + n * 0.004f;

        constexpr int kSegs = 48;
        float verts[kSegs * 3];
        for (int i = 0; i < kSegs; ++i) {
            float ang = (static_cast<float>(i) / static_cast<float>(kSegs)) * 2.0f * kPi;
            Vec3 p = center + (t * std::cos(ang) + b * std::sin(ang)) * cursorRadius;
            verts[i * 3 + 0] = p.x;
            verts[i * 3 + 1] = p.y;
            verts[i * 3 + 2] = p.z;
        }

        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(lineProgram_);
        glUniformMatrix4fv(uLineMvp_, 1, GL_FALSE, mvp.m);
        glUniform4f(uLineColor_, 0.95f, 0.97f, 1.0f, 0.85f);
        glBindVertexArray(cursorVao_);
        glBindBuffer(GL_ARRAY_BUFFER, cursorVbo_);
        glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
        glDrawArrays(GL_LINE_LOOP, 0, kSegs);
        glBindVertexArray(0);
        glDisable(GL_BLEND);
        glEnable(GL_CULL_FACE);
    }
}

} // namespace kp
