#pragma once

#include "MeshData.h"
#include "VecMath.h"

#include <GLES3/gl3.h>
#include <cstdint>
#include <vector>

namespace kp {

class PbrRenderer {
public:
    bool init();
    void destroy();

    void uploadMesh(const PaintMesh& mesh);
    void uploadTexturesFull(
        int width,
        int height,
        const std::vector<uint8_t>& baseColorRgba,
        const std::vector<uint8_t>& metalRoughRgba
    );
    void uploadTexturesSubRect(
        int docWidth,
        const DirtyRect& rect,
        const std::vector<uint8_t>& baseColorRgba,
        const std::vector<uint8_t>& metalRoughRgba
    );

    void setClearColor(float r, float g, float b);

    void draw(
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
        GLuint overrideBaseColorTex = 0,
        GLuint overrideMetalRoughTex = 0,
        int envPreset = 0,
        GLuint normalTex = 0,
        GLuint emissiveTex = 0,
        GLuint partMaskTex = 0,
        bool showPartMask = false
    );

    GLuint meshVao() const { return meshVao_; }
    GLuint meshVbo() const { return meshVbo_; }
    GLsizei indexCount() const { return indexCount_; }

private:
    GLuint pbrProgram_ = 0;
    GLuint lineProgram_ = 0;
    GLuint uvQuadProgram_ = 0;
    GLuint uvWireProgram_ = 0;

    GLuint meshVao_ = 0;
    GLuint meshVbo_ = 0;
    GLuint meshIbo_ = 0;
    GLsizei indexCount_ = 0;

    GLuint uvQuadVao_ = 0;
    GLuint uvWireVao_ = 0;
    GLuint uvWireVbo_ = 0;
    GLsizei uvWireVertCount_ = 0;

    GLuint texBaseColor_ = 0;
    GLuint texMetalRough_ = 0;
    GLuint defaultNormalTex_ = 0;
    GLuint defaultEmissiveTex_ = 0;
    GLuint defaultMaskTex_ = 0;
    int texW_ = 0;
    int texH_ = 0;
    std::vector<uint8_t> subColorBuf_;
    std::vector<uint8_t> subMrBuf_;

    GLuint cursorVao_ = 0;
    GLuint cursorVbo_ = 0;

    float clearR_ = 0.086f;
    float clearG_ = 0.094f;
    float clearB_ = 0.114f;

    // Uniform locations
    GLint uMvp_ = -1;
    GLint uEyePos_ = -1;
    GLint uEnvRotCS_ = -1;
    GLint uExposure_ = -1;
    GLint uViewMode_ = -1;
    GLint uBaseColorMap_ = -1;
    GLint uMetalRoughMap_ = -1;
    GLint uEnvPreset_ = -1;
    GLint uNormalMap_ = -1;
    GLint uEmissiveMap_ = -1;
    GLint uPartMaskMap_ = -1;
    GLint uShowPartMask_ = -1;

    GLint uLineMvp_ = -1;
    GLint uLineColor_ = -1;
    GLint uUvQuadTex_ = -1;
    GLint uUvWireColor_ = -1;

    GLuint compileShader(GLenum type, const char* src);
    GLuint linkProgram(const char* vs, const char* fs);
};

} // namespace kp
