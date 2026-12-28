#include "GlbExporter.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <zlib.h>

namespace kp {

namespace {

void appendU32LE(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void appendU32BE(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void appendFloatLE(std::vector<uint8_t>& buf, float f) {
    uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    appendU32LE(buf, u);
}

void padTo4(std::vector<uint8_t>& buf, uint8_t padByte) {
    while ((buf.size() & 3u) != 0u) {
        buf.push_back(padByte);
    }
}

void appendPngChunk(std::vector<uint8_t>& out, const char type[4], const uint8_t* data, size_t len) {
    appendU32BE(out, static_cast<uint32_t>(len));
    size_t typePos = out.size();
    out.insert(out.end(), type, type + 4);
    if (len > 0 && data) {
        out.insert(out.end(), data, data + len);
    }
    uLong crc = crc32(0L, Z_NULL, 0);
    crc = crc32(crc, out.data() + typePos, static_cast<uInt>(4 + len));
    appendU32BE(out, static_cast<uint32_t>(crc));
}

} // namespace

std::vector<uint8_t> encodePngRgba(int width, int height, const uint8_t* rgba, int compressionLevel) {
    std::vector<uint8_t> out;
    if (width <= 0 || height <= 0 || !rgba) return out;

    const uint8_t sig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
    out.insert(out.end(), sig, sig + 8);

    std::vector<uint8_t> ihdr;
    appendU32BE(ihdr, static_cast<uint32_t>(width));
    appendU32BE(ihdr, static_cast<uint32_t>(height));
    ihdr.push_back(8); // bit depth
    ihdr.push_back(6); // RGBA
    ihdr.push_back(0); // compression
    ihdr.push_back(0); // filter
    ihdr.push_back(0); // interlace
    appendPngChunk(out, "IHDR", ihdr.data(), ihdr.size());

    const size_t rowBytes = static_cast<size_t>(width) * 4u;
    std::vector<uint8_t> raw(static_cast<size_t>(height) * (rowBytes + 1u));
    for (int y = 0; y < height; ++y) {
        size_t dstOff = static_cast<size_t>(y) * (rowBytes + 1u);
        raw[dstOff] = 0u; // Filter type None
        std::memcpy(&raw[dstOff + 1u], rgba + static_cast<size_t>(y) * rowBytes, rowBytes);
    }

    uLongf compLen = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> comp(compLen);
    if (compress2(comp.data(), &compLen, raw.data(), static_cast<uLong>(raw.size()), compressionLevel) == Z_OK) {
        appendPngChunk(out, "IDAT", comp.data(), static_cast<size_t>(compLen));
    }

    appendPngChunk(out, "IEND", nullptr, 0);
    return out;
}

std::vector<uint8_t> exportChannelPng(
    const std::vector<uint8_t>& compBaseColorRgba,
    const std::vector<uint8_t>& compMetalRoughRgba,
    int texW,
    int texH,
    int channelKind,
    const std::vector<uint8_t>* compNormalRgba,
    const std::vector<uint8_t>* compEmissiveRgba
) {
    const size_t pxCount = static_cast<size_t>(texW) * static_cast<size_t>(texH);
    if (pxCount == 0) return {};

    if (channelKind == 4) {
        if (compNormalRgba && compNormalRgba->size() >= pxCount * 4u) {
            return encodePngRgba(texW, texH, compNormalRgba->data());
        }
        std::vector<uint8_t> flat(pxCount * 4u);
        for (size_t i = 0; i < pxCount; ++i) {
            flat[i * 4u + 0u] = 128u;
            flat[i * 4u + 1u] = 128u;
            flat[i * 4u + 2u] = 255u;
            flat[i * 4u + 3u] = 255u;
        }
        return encodePngRgba(texW, texH, flat.data());
    }
    if (channelKind == 5) {
        if (compEmissiveRgba && compEmissiveRgba->size() >= pxCount * 4u) {
            return encodePngRgba(texW, texH, compEmissiveRgba->data());
        }
        std::vector<uint8_t> black(pxCount * 4u, 0u);
        for (size_t i = 0; i < pxCount; ++i) black[i * 4u + 3u] = 255u;
        return encodePngRgba(texW, texH, black.data());
    }

    if (compBaseColorRgba.size() < pxCount * 4u || compMetalRoughRgba.size() < pxCount * 4u) {
        return {};
    }
    if (channelKind == 0) {
        return encodePngRgba(texW, texH, compBaseColorRgba.data());
    }
    if (channelKind == 3) {
        return encodePngRgba(texW, texH, compMetalRoughRgba.data());
    }
    std::vector<uint8_t> gray(pxCount * 4u, 255u);
    const size_t srcChan = (channelKind == 2) ? 2u : 1u; // B=metallic, G=roughness
    for (size_t i = 0; i < pxCount; ++i) {
        uint8_t v = compMetalRoughRgba[i * 4u + srcChan];
        gray[i * 4u + 0u] = v;
        gray[i * 4u + 1u] = v;
        gray[i * 4u + 2u] = v;
        gray[i * 4u + 3u] = 255u;
    }
    return encodePngRgba(texW, texH, gray.data());
}

std::vector<uint8_t> exportGlb(
    const PaintMesh& mesh,
    const std::vector<uint8_t>& compBaseColorRgba,
    const std::vector<uint8_t>& compMetalRoughRgba,
    int texW,
    int texH,
    const std::vector<uint8_t>* compNormalRgba,
    const std::vector<uint8_t>* compEmissiveRgba
) {
    if (mesh.vertices.empty() || mesh.indices.empty()) return {};

    std::vector<uint8_t> basePng = encodePngRgba(texW, texH, compBaseColorRgba.data());
    std::vector<uint8_t> mrPng = encodePngRgba(texW, texH, compMetalRoughRgba.data());
    if (basePng.empty() || mrPng.empty()) return {};

    const size_t pxCount = static_cast<size_t>(texW) * static_cast<size_t>(texH);
    const bool hasNormal = compNormalRgba && compNormalRgba->size() >= pxCount * 4u;
    const bool hasEmissive = compEmissiveRgba && compEmissiveRgba->size() >= pxCount * 4u;

    std::vector<uint8_t> normPng;
    if (hasNormal) normPng = encodePngRgba(texW, texH, compNormalRgba->data());
    std::vector<uint8_t> emPng;
    if (hasEmissive) emPng = encodePngRgba(texW, texH, compEmissiveRgba->data());

    std::vector<uint8_t> bin;
    Vec3 posMin{ std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max()};
    Vec3 posMax{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};

    // BufferView 0: POSITION
    const size_t posOff = bin.size();
    for (const auto& v : mesh.vertices) {
        appendFloatLE(bin, v.pos.x);
        appendFloatLE(bin, v.pos.y);
        appendFloatLE(bin, v.pos.z);
        posMin = minVec3(posMin, v.pos);
        posMax = maxVec3(posMax, v.pos);
    }
    const size_t posLen = bin.size() - posOff;
    padTo4(bin, 0);

    // BufferView 1: NORMAL
    const size_t normOff = bin.size();
    for (const auto& v : mesh.vertices) {
        Vec3 n = normalize(v.normal);
        appendFloatLE(bin, n.x);
        appendFloatLE(bin, n.y);
        appendFloatLE(bin, n.z);
    }
    const size_t normLen = bin.size() - normOff;
    padTo4(bin, 0);

    // BufferView 2: TEXCOORD_0
    const size_t uvOff = bin.size();
    for (const auto& v : mesh.vertices) {
        appendFloatLE(bin, v.uv.x);
        appendFloatLE(bin, v.uv.y);
    }
    const size_t uvLen = bin.size() - uvOff;
    padTo4(bin, 0);

    // BufferView 3: indices (UNSIGNED_INT)
    const size_t idxOff = bin.size();
    for (uint32_t i : mesh.indices) {
        appendU32LE(bin, i);
    }
    const size_t idxLen = bin.size() - idxOff;
    padTo4(bin, 0);

    // BufferView 4: baseColor PNG
    const size_t basePngOff = bin.size();
    bin.insert(bin.end(), basePng.begin(), basePng.end());
    const size_t basePngLen = basePng.size();
    padTo4(bin, 0);

    // BufferView 5: metallicRoughness PNG
    const size_t mrPngOff = bin.size();
    bin.insert(bin.end(), mrPng.begin(), mrPng.end());
    const size_t mrPngLen = mrPng.size();
    padTo4(bin, 0);

    int nextBv = 6;
    int nextImg = 2;
    int normBv = -1, normTexIdx = -1;
    size_t normPngOff = 0, normPngLen = 0;
    if (!normPng.empty()) {
        normBv = nextBv++;
        normTexIdx = nextImg++;
        normPngOff = bin.size();
        bin.insert(bin.end(), normPng.begin(), normPng.end());
        normPngLen = normPng.size();
        padTo4(bin, 0);
    }

    int emBv = -1, emTexIdx = -1;
    size_t emPngOff = 0, emPngLen = 0;
    if (!emPng.empty()) {
        emBv = nextBv++;
        emTexIdx = nextImg++;
        emPngOff = bin.size();
        bin.insert(bin.end(), emPng.begin(), emPng.end());
        emPngLen = emPng.size();
        padTo4(bin, 0);
    }

    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << std::fixed << std::setprecision(6);

    json << "{"
         << "\"asset\":{\"version\":\"2.0\",\"generator\":\"KorbeloPaint\"},"
         << "\"scene\":0,"
         << "\"scenes\":[{\"nodes\":[0]}],"
         << "\"nodes\":[{\"mesh\":0,\"name\":\"PaintedModel\"}],"
         << "\"buffers\":[{\"byteLength\":" << bin.size() << "}],"
         << "\"bufferViews\":["
         << "{\"buffer\":0,\"byteOffset\":" << posOff << ",\"byteLength\":" << posLen << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << normOff << ",\"byteLength\":" << normLen << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << uvOff << ",\"byteLength\":" << uvLen << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << idxOff << ",\"byteLength\":" << idxLen << ",\"target\":34963},"
         << "{\"buffer\":0,\"byteOffset\":" << basePngOff << ",\"byteLength\":" << basePngLen << "},"
         << "{\"buffer\":0,\"byteOffset\":" << mrPngOff << ",\"byteLength\":" << mrPngLen << "}";
    if (normBv >= 0) {
        json << ",{\"buffer\":0,\"byteOffset\":" << normPngOff << ",\"byteLength\":" << normPngLen << "}";
    }
    if (emBv >= 0) {
        json << ",{\"buffer\":0,\"byteOffset\":" << emPngOff << ",\"byteLength\":" << emPngLen << "}";
    }
    json << "],"
         << "\"accessors\":["
         << "{\"bufferView\":0,\"componentType\":5126,\"count\":" << mesh.vertices.size()
         << ",\"type\":\"VEC3\",\"min\":[" << posMin.x << "," << posMin.y << "," << posMin.z << "]"
         << ",\"max\":[" << posMax.x << "," << posMax.y << "," << posMax.z << "]},"
         << "{\"bufferView\":1,\"componentType\":5126,\"count\":" << mesh.vertices.size() << ",\"type\":\"VEC3\"},"
         << "{\"bufferView\":2,\"componentType\":5126,\"count\":" << mesh.vertices.size() << ",\"type\":\"VEC2\"},"
         << "{\"bufferView\":3,\"componentType\":5125,\"count\":" << mesh.indices.size() << ",\"type\":\"SCALAR\"}"
         << "],"
         << "\"samplers\":[{\"magFilter\":9729,\"minFilter\":9729,\"wrapS\":33071,\"wrapT\":33071}],"
         << "\"images\":["
         << "{\"bufferView\":4,\"mimeType\":\"image/png\",\"name\":\"BaseColor\"},"
         << "{\"bufferView\":5,\"mimeType\":\"image/png\",\"name\":\"MetallicRoughness\"}";
    if (normBv >= 0) {
        json << ",{\"bufferView\":" << normBv << ",\"mimeType\":\"image/png\",\"name\":\"Normal\"}";
    }
    if (emBv >= 0) {
        json << ",{\"bufferView\":" << emBv << ",\"mimeType\":\"image/png\",\"name\":\"Emissive\"}";
    }
    json << "],"
         << "\"textures\":["
         << "{\"sampler\":0,\"source\":0},"
         << "{\"sampler\":0,\"source\":1}";
    if (normTexIdx >= 0) json << ",{\"sampler\":0,\"source\":" << normTexIdx << "}";
    if (emTexIdx >= 0) json << ",{\"sampler\":0,\"source\":" << emTexIdx << "}";
    json << "],"
         << "\"materials\":[{\"name\":\"KorbeloPBR\",\"pbrMetallicRoughness\":{"
         << "\"baseColorTexture\":{\"index\":0},"
         << "\"metallicRoughnessTexture\":{\"index\":1},"
         << "\"metallicFactor\":1.0,\"roughnessFactor\":1.0}";
    if (normTexIdx >= 0) json << ",\"normalTexture\":{\"index\":" << normTexIdx << "}";
    if (emTexIdx >= 0) json << ",\"emissiveTexture\":{\"index\":" << emTexIdx << "},\"emissiveFactor\":[1.0,1.0,1.0]";
    json << "}],"
         << "\"meshes\":[{\"name\":\"PaintedMesh\",\"primitives\":[{"
         << "\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},"
         << "\"indices\":3,\"material\":0"
         << "}]}]"
         << "}";

    std::string js = json.str();
    std::vector<uint8_t> jsonChunk(js.begin(), js.end());
    padTo4(jsonChunk, 0x20u);

    const uint32_t totalLen = static_cast<uint32_t>(12 + 8 + jsonChunk.size() + 8 + bin.size());
    std::vector<uint8_t> glb;
    glb.reserve(totalLen);

    // Header
    appendU32LE(glb, 0x46546C67u); // 'glTF'
    appendU32LE(glb, 2u);
    appendU32LE(glb, totalLen);

    // JSON Chunk
    appendU32LE(glb, static_cast<uint32_t>(jsonChunk.size()));
    appendU32LE(glb, 0x4E4F534Au); // 'JSON'
    glb.insert(glb.end(), jsonChunk.begin(), jsonChunk.end());

    // BIN Chunk
    appendU32LE(glb, static_cast<uint32_t>(bin.size()));
    appendU32LE(glb, 0x004E4942u); // 'BIN\0'
    glb.insert(glb.end(), bin.begin(), bin.end());

    return glb;
}

std::vector<uint8_t> exportMeshOnlyGlb(const PaintMesh& mesh) {
    if (mesh.vertices.empty() || mesh.indices.empty()) return {};

    std::vector<uint8_t> bin;
    Vec3 posMin{ std::numeric_limits<float>::max(),  std::numeric_limits<float>::max(),  std::numeric_limits<float>::max()};
    Vec3 posMax{-std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max()};

    const size_t posOff = bin.size();
    for (const auto& v : mesh.vertices) {
        appendFloatLE(bin, v.pos.x);
        appendFloatLE(bin, v.pos.y);
        appendFloatLE(bin, v.pos.z);
        posMin = minVec3(posMin, v.pos);
        posMax = maxVec3(posMax, v.pos);
    }
    const size_t posLen = bin.size() - posOff;
    padTo4(bin, 0);

    const size_t normOff = bin.size();
    for (const auto& v : mesh.vertices) {
        Vec3 n = normalize(v.normal);
        appendFloatLE(bin, n.x);
        appendFloatLE(bin, n.y);
        appendFloatLE(bin, n.z);
    }
    const size_t normLen = bin.size() - normOff;
    padTo4(bin, 0);

    const size_t uvOff = bin.size();
    for (const auto& v : mesh.vertices) {
        appendFloatLE(bin, v.uv.x);
        appendFloatLE(bin, v.uv.y);
    }
    const size_t uvLen = bin.size() - uvOff;
    padTo4(bin, 0);

    const size_t idxOff = bin.size();
    for (uint32_t i : mesh.indices) {
        appendU32LE(bin, i);
    }
    const size_t idxLen = bin.size() - idxOff;
    padTo4(bin, 0);

    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << std::fixed << std::setprecision(6);
    json << "{"
         << "\"asset\":{\"version\":\"2.0\",\"generator\":\"KorbeloPaintAutosave\"},"
         << "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
         << "\"nodes\":[{\"mesh\":0,\"name\":\"AutosaveModel\"}],"
         << "\"buffers\":[{\"byteLength\":" << bin.size() << "}],"
         << "\"bufferViews\":["
         << "{\"buffer\":0,\"byteOffset\":" << posOff << ",\"byteLength\":" << posLen << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << normOff << ",\"byteLength\":" << normLen << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << uvOff << ",\"byteLength\":" << uvLen << ",\"target\":34962},"
         << "{\"buffer\":0,\"byteOffset\":" << idxOff << ",\"byteLength\":" << idxLen << ",\"target\":34963}"
         << "],"
         << "\"accessors\":["
         << "{\"bufferView\":0,\"componentType\":5126,\"count\":" << mesh.vertices.size()
         << ",\"type\":\"VEC3\",\"min\":[" << posMin.x << "," << posMin.y << "," << posMin.z << "]"
         << ",\"max\":[" << posMax.x << "," << posMax.y << "," << posMax.z << "]},"
         << "{\"bufferView\":1,\"componentType\":5126,\"count\":" << mesh.vertices.size() << ",\"type\":\"VEC3\"},"
         << "{\"bufferView\":2,\"componentType\":5126,\"count\":" << mesh.vertices.size() << ",\"type\":\"VEC2\"},"
         << "{\"bufferView\":3,\"componentType\":5125,\"count\":" << mesh.indices.size() << ",\"type\":\"SCALAR\"}"
         << "],"
         << "\"meshes\":[{\"name\":\"AutosaveMesh\",\"primitives\":[{"
         << "\"attributes\":{\"POSITION\":0,\"NORMAL\":1,\"TEXCOORD_0\":2},"
         << "\"indices\":3"
         << "}]}]"
         << "}";

    std::string js = json.str();
    std::vector<uint8_t> jsonChunk(js.begin(), js.end());
    padTo4(jsonChunk, 0x20u);

    const uint32_t totalLen = static_cast<uint32_t>(12 + 8 + jsonChunk.size() + 8 + bin.size());
    std::vector<uint8_t> glb;
    glb.reserve(totalLen);
    appendU32LE(glb, 0x46546C67u);
    appendU32LE(glb, 2u);
    appendU32LE(glb, totalLen);
    appendU32LE(glb, static_cast<uint32_t>(jsonChunk.size()));
    appendU32LE(glb, 0x4E4F534Au);
    glb.insert(glb.end(), jsonChunk.begin(), jsonChunk.end());
    appendU32LE(glb, static_cast<uint32_t>(bin.size()));
    appendU32LE(glb, 0x004E4942u);
    glb.insert(glb.end(), bin.begin(), bin.end());
    return glb;
}

} // namespace kp
