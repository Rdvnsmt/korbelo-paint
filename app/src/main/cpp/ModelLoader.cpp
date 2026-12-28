#include "ModelLoader.h"

#include "MiniJson.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace kp {

namespace {

inline uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline uint16_t readU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline float readF32LE(const uint8_t* p) {
    float f = 0.0f;
    std::memcpy(&f, p, 4);
    return f;
}

int componentSize(int componentType) {
    switch (componentType) {
        case 5120: // BYTE
        case 5121: return 1; // UBYTE
        case 5122: // SHORT
        case 5123: return 2; // USHORT
        case 5125: // UINT
        case 5126: return 4; // FLOAT
        default: return 0;
    }
}

int typeCount(const std::string& t) {
    if (t == "SCALAR") return 1;
    if (t == "VEC2") return 2;
    if (t == "VEC3") return 3;
    if (t == "VEC4") return 4;
    if (t == "MAT4") return 16;
    return 0;
}

float readComponentAsFloat(const uint8_t* p, int componentType, bool normalized) {
    switch (componentType) {
        case 5126: return readF32LE(p);
        case 5121: {
            float v = static_cast<float>(*p);
            return normalized ? (v / 255.0f) : v;
        }
        case 5123: {
            float v = static_cast<float>(readU16LE(p));
            return normalized ? (v / 65535.0f) : v;
        }
        case 5120: {
            int8_t s = static_cast<int8_t>(*p);
            return normalized ? std::max(s / 127.0f, -1.0f) : static_cast<float>(s);
        }
        case 5122: {
            int16_t s = static_cast<int16_t>(readU16LE(p));
            return normalized ? std::max(s / 32767.0f, -1.0f) : static_cast<float>(s);
        }
        default: return 0.0f;
    }
}

uint32_t readIndexVal(const uint8_t* p, int componentType) {
    switch (componentType) {
        case 5121: return *p;
        case 5123: return readU16LE(p);
        case 5125: return readU32LE(p);
        default: return 0;
    }
}

struct AccessorView {
    const uint8_t* base = nullptr;
    size_t count = 0;
    size_t stride = 0;
    int componentType = 0;
    int numComps = 0;
    bool normalized = false;
    bool valid() const { return base != nullptr && count > 0 && numComps > 0; }
    const uint8_t* elem(size_t i) const { return base + i * stride; }
};

AccessorView resolveAccessor(
    const JsonValue& root,
    int accessorIdx,
    const uint8_t* binData,
    size_t binSize
) {
    AccessorView av;
    const auto* accessors = root.get("accessors");
    const auto* bufferViews = root.get("bufferViews");
    if (!accessors || !bufferViews || accessorIdx < 0) return av;
    const auto* acc = accessors->at(static_cast<size_t>(accessorIdx));
    if (!acc) return av;
    int bvIdx = acc->getInt("bufferView", -1);
    if (bvIdx < 0) return av;
    const auto* bv = bufferViews->at(static_cast<size_t>(bvIdx));
    if (!bv) return av;

    int compType = acc->getInt("componentType", 0);
    int cSize = componentSize(compType);
    int nComps = typeCount(acc->getString("type"));
    if (cSize == 0 || nComps == 0) return av;

    size_t count = static_cast<size_t>(acc->getInt("count", 0));
    size_t bvOffset = static_cast<size_t>(bv->getInt("byteOffset", 0));
    size_t bvLen = static_cast<size_t>(bv->getInt("byteLength", 0));
    size_t accOffset = static_cast<size_t>(acc->getInt("byteOffset", 0));
    size_t stride = static_cast<size_t>(bv->getInt("byteStride", 0));
    if (stride == 0) stride = static_cast<size_t>(cSize * nComps);

    size_t start = bvOffset + accOffset;
    if (start >= binSize || bvOffset + bvLen > binSize) return av;
    size_t needed = (count > 0) ? ((count - 1) * stride + static_cast<size_t>(cSize * nComps)) : 0;
    if (start + needed > binSize) return av;

    av.base = binData + start;
    av.count = count;
    av.stride = stride;
    av.componentType = compType;
    av.numComps = nComps;
    const auto* normNode = acc->get("normalized");
    av.normalized = normNode && normNode->isBool() && normNode->boolVal;
    return av;
}

Mat4 readNodeMatrix(const JsonValue& node) {
    if (const auto* matArr = node.get("matrix"); matArr && matArr->size() == 16) {
        Mat4 m;
        for (size_t i = 0; i < 16; ++i) {
            m.m[i] = static_cast<float>(matArr->at(i)->numVal);
        }
        return m;
    }
    Vec3 t{0, 0, 0};
    Vec3 s{1, 1, 1};
    float qx = 0, qy = 0, qz = 0, qw = 1;
    if (const auto* ta = node.get("translation"); ta && ta->size() == 3) {
        t = {static_cast<float>(ta->at(0)->numVal), static_cast<float>(ta->at(1)->numVal), static_cast<float>(ta->at(2)->numVal)};
    }
    if (const auto* ra = node.get("rotation"); ra && ra->size() == 4) {
        qx = static_cast<float>(ra->at(0)->numVal);
        qy = static_cast<float>(ra->at(1)->numVal);
        qz = static_cast<float>(ra->at(2)->numVal);
        qw = static_cast<float>(ra->at(3)->numVal);
    }
    if (const auto* sa = node.get("scale"); sa && sa->size() == 3) {
        s = {static_cast<float>(sa->at(0)->numVal), static_cast<float>(sa->at(1)->numVal), static_cast<float>(sa->at(2)->numVal)};
    }
    return Mat4::translation(t) * Mat4::fromQuat(qx, qy, qz, qw) * Mat4::scale(s);
}

void extractGltfTextureBytes(
    const JsonValue* texInfo,
    const JsonValue* textures,
    const JsonValue* images,
    const JsonValue* bufferViews,
    const uint8_t* binData,
    size_t binSize,
    std::vector<uint8_t>& outBytes
) {
    if (!texInfo || !textures || !images || !bufferViews || !binData) return;
    int texIdx = texInfo->getInt("index", -1);
    if (texIdx < 0) return;
    const auto* tex = textures->at(static_cast<size_t>(texIdx));
    if (!tex) return;
    int srcIdx = tex->getInt("source", -1);
    if (srcIdx < 0) return;
    const auto* img = images->at(static_cast<size_t>(srcIdx));
    if (!img) return;
    int bvIdx = img->getInt("bufferView", -1);
    if (bvIdx < 0) return;
    const auto* bv = bufferViews->at(static_cast<size_t>(bvIdx));
    if (!bv) return;
    size_t off = static_cast<size_t>(bv->getInt("byteOffset", 0));
    size_t len = static_cast<size_t>(bv->getInt("byteLength", 0));
    if (off + len <= binSize && len > 0) {
        outBytes.assign(binData + off, binData + off + len);
    }
}

void appendGltfMesh(
    const JsonValue& root,
    int meshIdx,
    const Mat4& worldMat,
    const uint8_t* binData,
    size_t binSize,
    PaintMesh& outMesh,
    bool& extractedMaterial
) {
    const auto* meshes = root.get("meshes");
    if (!meshes || meshIdx < 0) return;
    const auto* gm = meshes->at(static_cast<size_t>(meshIdx));
    if (!gm) return;
    const auto* prims = gm->get("primitives");
    if (!prims || !prims->isArray()) return;

    const auto* materials = root.get("materials");
    const auto* textures = root.get("textures");
    const auto* images = root.get("images");
    const auto* bufferViews = root.get("bufferViews");

    for (size_t pi = 0; pi < prims->size(); ++pi) {
        const auto* prim = prims->at(pi);
        if (!prim) continue;
        int mode = prim->getInt("mode", 4);
        if (mode != 4) continue; // Only TRIANGLES
        const auto* attrs = prim->get("attributes");
        if (!attrs) continue;

        int posIdx = attrs->getInt("POSITION", -1);
        if (posIdx < 0) continue;
        AccessorView posAv = resolveAccessor(root, posIdx, binData, binSize);
        if (!posAv.valid() || posAv.numComps < 3) continue;

        AccessorView normAv = resolveAccessor(root, attrs->getInt("NORMAL", -1), binData, binSize);
        AccessorView uvAv = resolveAccessor(root, attrs->getInt("TEXCOORD_0", -1), binData, binSize);
        AccessorView colAv = resolveAccessor(root, attrs->getInt("COLOR_0", -1), binData, binSize);
        AccessorView idxAv = resolveAccessor(root, prim->getInt("indices", -1), binData, binSize);

        uint32_t baseVertex = static_cast<uint32_t>(outMesh.vertices.size());
        outMesh.vertices.reserve(outMesh.vertices.size() + posAv.count);

        for (size_t i = 0; i < posAv.count; ++i) {
            const uint8_t* pp = posAv.elem(i);
            int cs = componentSize(posAv.componentType);
            Vec3 p{
                readComponentAsFloat(pp + 0 * cs, posAv.componentType, posAv.normalized),
                readComponentAsFloat(pp + 1 * cs, posAv.componentType, posAv.normalized),
                readComponentAsFloat(pp + 2 * cs, posAv.componentType, posAv.normalized)
            };
            Vertex v;
            v.pos = worldMat.transformPoint(p);

            if (normAv.valid() && normAv.count == posAv.count && normAv.numComps >= 3) {
                const uint8_t* np = normAv.elem(i);
                int ncs = componentSize(normAv.componentType);
                Vec3 n{
                    readComponentAsFloat(np + 0 * ncs, normAv.componentType, normAv.normalized),
                    readComponentAsFloat(np + 1 * ncs, normAv.componentType, normAv.normalized),
                    readComponentAsFloat(np + 2 * ncs, normAv.componentType, normAv.normalized)
                };
                v.normal = worldMat.transformNormal(n);
            } else {
                v.normal = {0.0f, 0.0f, 0.0f};
            }

            if (uvAv.valid() && uvAv.count == posAv.count && uvAv.numComps >= 2) {
                const uint8_t* up = uvAv.elem(i);
                int ucs = componentSize(uvAv.componentType);
                v.uv = {
                    readComponentAsFloat(up + 0 * ucs, uvAv.componentType, uvAv.normalized),
                    readComponentAsFloat(up + 1 * ucs, uvAv.componentType, uvAv.normalized)
                };
                v.oldUv = v.uv;
                outMesh.hasUv = true;
            }

            if (colAv.valid() && colAv.count == posAv.count && colAv.numComps >= 3) {
                const uint8_t* cp = colAv.elem(i);
                int ccs = componentSize(colAv.componentType);
                bool isNorm = colAv.normalized || colAv.componentType != 5126;
                float r = readComponentAsFloat(cp + 0 * ccs, colAv.componentType, isNorm);
                float g = readComponentAsFloat(cp + 1 * ccs, colAv.componentType, isNorm);
                float b = readComponentAsFloat(cp + 2 * ccs, colAv.componentType, isNorm);
                float a = (colAv.numComps >= 4) ? readComponentAsFloat(cp + 3 * ccs, colAv.componentType, isNorm) : 1.0f;
                v.color = {clampf(r, 0.0f, 1.0f), clampf(g, 0.0f, 1.0f), clampf(b, 0.0f, 1.0f), clampf(a, 0.0f, 1.0f)};
                outMesh.hasVertexColor = true;
            }

            outMesh.vertices.push_back(v);
        }

        if (idxAv.valid()) {
            size_t triCount = idxAv.count / 3;
            outMesh.indices.reserve(outMesh.indices.size() + triCount * 3);
            for (size_t i = 0; i < triCount * 3; ++i) {
                uint32_t idx = readIndexVal(idxAv.elem(i), idxAv.componentType);
                if (idx < posAv.count) {
                    outMesh.indices.push_back(baseVertex + idx);
                } else {
                    outMesh.indices.push_back(baseVertex);
                }
            }
        } else {
            size_t triCount = posAv.count / 3;
            for (size_t i = 0; i < triCount * 3; ++i) {
                outMesh.indices.push_back(baseVertex + static_cast<uint32_t>(i));
            }
        }

        if (!extractedMaterial && materials) {
            int matIdx = prim->getInt("material", -1);
            if (matIdx >= 0) {
                if (const auto* mat = materials->at(static_cast<size_t>(matIdx))) {
                    extractedMaterial = true;
                    if (const auto* pbr = mat->get("pbrMetallicRoughness")) {
                        if (const auto* bcf = pbr->get("baseColorFactor"); bcf && bcf->size() >= 4) {
                            outMesh.baseColorFactor = {
                                static_cast<float>(bcf->at(0)->numVal),
                                static_cast<float>(bcf->at(1)->numVal),
                                static_cast<float>(bcf->at(2)->numVal),
                                static_cast<float>(bcf->at(3)->numVal)
                            };
                        }
                        extractGltfTextureBytes(pbr->get("baseColorTexture"), textures, images, bufferViews, binData, binSize, outMesh.embeddedBaseTexBytes);
                        extractGltfTextureBytes(pbr->get("metallicRoughnessTexture"), textures, images, bufferViews, binData, binSize, outMesh.embeddedMetalRoughTexBytes);
                        const bool hasMrTex = !outMesh.embeddedMetalRoughTexBytes.empty();
                        outMesh.metallicFactor = static_cast<float>(pbr->getDouble("metallicFactor", hasMrTex ? 1.0 : 0.0));
                        outMesh.roughnessFactor = static_cast<float>(pbr->getDouble("roughnessFactor", hasMrTex ? 1.0 : 0.55));
                    }
                    if (const auto* nt = mat->get("normalTexture")) {
                        extractGltfTextureBytes(nt, textures, images, bufferViews, binData, binSize, outMesh.embeddedNormalTexBytes);
                        outMesh.normalScale = static_cast<float>(nt->getDouble("scale", 1.0));
                    }
                    if (const auto* et = mat->get("emissiveTexture")) {
                        extractGltfTextureBytes(et, textures, images, bufferViews, binData, binSize, outMesh.embeddedEmissiveTexBytes);
                    }
                    if (const auto* ef = mat->get("emissiveFactor"); ef && ef->size() >= 3) {
                        outMesh.emissiveFactor = {
                            static_cast<float>(ef->at(0)->numVal),
                            static_cast<float>(ef->at(1)->numVal),
                            static_cast<float>(ef->at(2)->numVal)
                        };
                    } else if (!outMesh.embeddedEmissiveTexBytes.empty()) {
                        outMesh.emissiveFactor = {1.0f, 1.0f, 1.0f};
                    }
                }
            }
        }
    }
}

void traverseNode(
    const JsonValue& root,
    int nodeIdx,
    const Mat4& parentWorld,
    const uint8_t* binData,
    size_t binSize,
    PaintMesh& outMesh,
    bool& extractedMaterial
) {
    const auto* nodes = root.get("nodes");
    if (!nodes || nodeIdx < 0) return;
    const auto* node = nodes->at(static_cast<size_t>(nodeIdx));
    if (!node) return;

    Mat4 world = parentWorld * readNodeMatrix(*node);
    int meshIdx = node->getInt("mesh", -1);
    if (meshIdx >= 0) {
        appendGltfMesh(root, meshIdx, world, binData, binSize, outMesh, extractedMaterial);
    }
    if (const auto* children = node->get("children"); children && children->isArray()) {
        for (size_t i = 0; i < children->size(); ++i) {
            if (const auto* ci = children->at(i); ci && ci->isNumber()) {
                traverseNode(root, static_cast<int>(ci->numVal), world, binData, binSize, outMesh, extractedMaterial);
            }
        }
    }
}

void normalizeMeshScale(PaintMesh& mesh) {
    mesh.computeBounds();
    Vec3 center = mesh.bounds.center();
    float rad = mesh.bounds.radius();
    if (rad < 1e-5f || !std::isfinite(rad)) rad = 1.0f;
    float scale = 1.0f / rad;
    for (auto& v : mesh.vertices) {
        v.pos = (v.pos - center) * scale;
    }
    mesh.computeBounds();
}

} // namespace

PaintMesh createStarterModel() {
    PaintMesh mesh;
    mesh.name = "ShaderSphere";
    mesh.hasUv = true;
    mesh.hasVertexColor = false;
    mesh.baseColorFactor = {0.74f, 0.76f, 0.80f, 1.0f};
    mesh.roughnessFactor = 0.42f;
    mesh.metallicFactor = 0.0f;

    const int stacks = 36;
    const int slices = 54;
    const float r = 1.0f;

    for (int y = 0; y <= stacks; ++y) {
        float v = static_cast<float>(y) / static_cast<float>(stacks);
        // Keep a tiny gutter away from image edges
        float uvV = 0.02f + v * 0.96f;
        float phi = v * kPi;
        for (int x = 0; x <= slices; ++x) {
            float u = static_cast<float>(x) / static_cast<float>(slices);
            float uvU = 0.02f + u * 0.96f;
            float theta = u * 2.0f * kPi;

            Vec3 n{
                std::sin(phi) * std::cos(theta),
                std::cos(phi),
                std::sin(phi) * std::sin(theta)
            };
            Vertex vert;
            vert.pos = n * r;
            vert.normal = n;
            vert.uv = {uvU, uvV};
            vert.oldUv = vert.uv;
            vert.color = {0.74f, 0.76f, 0.80f, 1.0f};
            mesh.vertices.push_back(vert);
        }
    }

    const int row = slices + 1;
    for (int y = 0; y < stacks; ++y) {
        for (int x = 0; x < slices; ++x) {
            uint32_t i0 = static_cast<uint32_t>(y * row + x);
            uint32_t i1 = i0 + 1;
            uint32_t i2 = i0 + static_cast<uint32_t>(row);
            uint32_t i3 = i2 + 1;
            if (y > 0) {
                mesh.indices.push_back(i0);
                mesh.indices.push_back(i1);
                mesh.indices.push_back(i2);
            }
            if (y < stacks - 1) {
                mesh.indices.push_back(i1);
                mesh.indices.push_back(i3);
                mesh.indices.push_back(i2);
            }
        }
    }

    mesh.computeBounds();
    return mesh;
}

bool loadObj(const uint8_t* data, size_t size, PaintMesh& outMesh, std::string& outErr) {
    outMesh = PaintMesh{};
    outMesh.name = "OBJ_Model";
    std::vector<Vec3> positions;
    std::vector<Vec4> colors;
    std::vector<Vec2> uvs;
    std::vector<Vec3> normals;

    std::unordered_map<uint64_t, uint32_t> vertCache;

    auto resolveIdx = [](int raw, size_t count) -> int {
        if (raw > 0) return raw - 1;
        if (raw < 0) return static_cast<int>(count) + raw;
        return -1;
    };

    auto getOrCreateVertex = [&](int vi, int vti, int vni) -> uint32_t {
        uint64_t key = (static_cast<uint64_t>(vi + 1) << 42) ^
                       (static_cast<uint64_t>(vti + 1) << 21) ^
                       static_cast<uint64_t>(vni + 1);
        auto it = vertCache.find(key);
        if (it != vertCache.end()) return it->second;

        Vertex v;
        if (vi >= 0 && static_cast<size_t>(vi) < positions.size()) {
            v.pos = positions[vi];
            if (static_cast<size_t>(vi) < colors.size()) {
                v.color = colors[vi];
            }
        }
        if (vti >= 0 && static_cast<size_t>(vti) < uvs.size()) {
            // OBJ has v=0 at bottom; glTF/PNG has v=0 at top
            v.uv = {uvs[vti].x, 1.0f - uvs[vti].y};
            v.oldUv = v.uv;
            outMesh.hasUv = true;
        }
        if (vni >= 0 && static_cast<size_t>(vni) < normals.size()) {
            v.normal = normalize(normals[vni]);
        } else {
            v.normal = {0.0f, 0.0f, 0.0f};
        }
        uint32_t id = static_cast<uint32_t>(outMesh.vertices.size());
        outMesh.vertices.push_back(v);
        vertCache[key] = id;
        return id;
    };

    std::string text(reinterpret_cast<const char*>(data), size);
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ls(line);
        std::string tag;
        ls >> tag;
        if (tag == "v") {
            float x = 0, y = 0, z = 0;
            if (ls >> x >> y >> z) {
                positions.push_back({x, y, z});
                float r = 0, g = 0, b = 0;
                if (ls >> r >> g >> b) {
                    colors.push_back({clampf(r, 0.0f, 1.0f), clampf(g, 0.0f, 1.0f), clampf(b, 0.0f, 1.0f), 1.0f});
                    outMesh.hasVertexColor = true;
                } else {
                    colors.push_back({0.78f, 0.80f, 0.84f, 1.0f});
                }
            }
        } else if (tag == "vt") {
            float u = 0, v = 0;
            if (ls >> u >> v) {
                uvs.push_back({u, v});
            }
        } else if (tag == "vn") {
            float x = 0, y = 0, z = 0;
            if (ls >> x >> y >> z) {
                normals.push_back({x, y, z});
            }
        } else if (tag == "f") {
            std::vector<uint32_t> faceVerts;
            std::string tok;
            while (ls >> tok) {
                int vi = 0, vti = 0, vni = 0;
                size_t s1 = tok.find('/');
                if (s1 == std::string::npos) {
                    vi = std::atoi(tok.c_str());
                } else {
                    vi = std::atoi(tok.substr(0, s1).c_str());
                    size_t s2 = tok.find('/', s1 + 1);
                    if (s2 == std::string::npos) {
                        std::string ts = tok.substr(s1 + 1);
                        if (!ts.empty()) vti = std::atoi(ts.c_str());
                    } else {
                        std::string ts = tok.substr(s1 + 1, s2 - s1 - 1);
                        std::string ns = tok.substr(s2 + 1);
                        if (!ts.empty()) vti = std::atoi(ts.c_str());
                        if (!ns.empty()) vni = std::atoi(ns.c_str());
                    }
                }
                int rvi = resolveIdx(vi, positions.size());
                int rvti = resolveIdx(vti, uvs.size());
                int rvni = resolveIdx(vni, normals.size());
                if (rvi >= 0) {
                    faceVerts.push_back(getOrCreateVertex(rvi, rvti, rvni));
                }
            }
            for (size_t i = 1; i + 1 < faceVerts.size(); ++i) {
                outMesh.indices.push_back(faceVerts[0]);
                outMesh.indices.push_back(faceVerts[i]);
                outMesh.indices.push_back(faceVerts[i + 1]);
            }
        }
    }

    if (outMesh.vertices.empty() || outMesh.triangleCount() == 0) {
        outErr = "OBJ contains no valid triangles";
        return false;
    }

    outMesh.recomputeNormalsIfMissing(false);
    normalizeMeshScale(outMesh);
    return true;
}

bool loadGlb(const uint8_t* data, size_t size, PaintMesh& outMesh, std::string& outErr) {
    outMesh = PaintMesh{};
    outMesh.name = "GLB_Model";

    if (size < 20) {
        outErr = "GLB file too small";
        return false;
    }
    uint32_t magic = readU32LE(data);
    uint32_t version = readU32LE(data + 4);
    uint32_t totalLen = readU32LE(data + 8);
    if (magic != 0x46546C67u) { // 'glTF'
        outErr = "Invalid GLB magic header";
        return false;
    }
    if (version != 2) {
        outErr = "Only glTF 2.0 GLB is supported";
        return false;
    }
    size_t limit = std::min(size, static_cast<size_t>(totalLen));
    size_t pos = 12;

    const char* jsonPtr = nullptr;
    size_t jsonLen = 0;
    const uint8_t* binPtr = nullptr;
    size_t binLen = 0;

    while (pos + 8 <= limit) {
        uint32_t chunkLen = readU32LE(data + pos);
        uint32_t chunkType = readU32LE(data + pos + 4);
        pos += 8;
        if (pos + chunkLen > limit) break;
        if (chunkType == 0x4E4F534Au) { // JSON
            jsonPtr = reinterpret_cast<const char*>(data + pos);
            jsonLen = chunkLen;
        } else if (chunkType == 0x004E4942u) { // BIN
            binPtr = data + pos;
            binLen = chunkLen;
        }
        pos += chunkLen;
    }

    if (!jsonPtr || jsonLen == 0) {
        outErr = "GLB missing JSON chunk";
        return false;
    }
    if (!binPtr) {
        binLen = 0;
    }

    JsonValue root;
    if (!parseJson(jsonPtr, jsonLen, root, outErr)) {
        return false;
    }

    bool extractedMaterial = false;
    int sceneIdx = root.getInt("scene", 0);
    const auto* scenes = root.get("scenes");
    if (scenes && sceneIdx >= 0 && sceneIdx < static_cast<int>(scenes->size())) {
        const auto* scene = scenes->at(static_cast<size_t>(sceneIdx));
        if (const auto* nodes = scene ? scene->get("nodes") : nullptr; nodes && nodes->isArray()) {
            for (size_t i = 0; i < nodes->size(); ++i) {
                if (const auto* ni = nodes->at(i); ni && ni->isNumber()) {
                    traverseNode(root, static_cast<int>(ni->numVal), Mat4::identity(), binPtr, binLen, outMesh, extractedMaterial);
                }
            }
        }
    } else if (const auto* meshes = root.get("meshes"); meshes && meshes->isArray()) {
        for (size_t mi = 0; mi < meshes->size(); ++mi) {
            appendGltfMesh(root, static_cast<int>(mi), Mat4::identity(), binPtr, binLen, outMesh, extractedMaterial);
        }
    }

    if (outMesh.vertices.empty() || outMesh.triangleCount() == 0) {
        outErr = "GLB contains no valid triangle geometry";
        return false;
    }

    outMesh.recomputeNormalsIfMissing(false);
    normalizeMeshScale(outMesh);
    return true;
}

} // namespace kp
