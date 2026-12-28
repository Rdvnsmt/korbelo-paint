#pragma once

#include "MeshData.h"

#include <cstdint>
#include <string>

namespace kp {

PaintMesh createStarterModel();
bool loadObj(const uint8_t* data, size_t size, PaintMesh& outMesh, std::string& outErr);
bool loadGlb(const uint8_t* data, size_t size, PaintMesh& outMesh, std::string& outErr);

} // namespace kp
