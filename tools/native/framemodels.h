// Moonlight XR for Frame: converts SteamVR's Steam Frame controller render models into the client's
// model format (MXFM). Replaces tools/frame-models/frame-controller-models.py: the same files, byte for
// byte. The client can draw a model at each hand's grip (Settings, controller model); it ships no Frame
// controller. On the Frame this reads the real controllers' models that SteamVR's own frame_controller
// driver keeps and writes them as textured `.model` files. Valve's models are only read from your own
// SteamVR install on this machine, never redistributed: nothing this writes belongs in git or in a
// release (packaging/install.sh runs it at install time). GPLv3.
//
//   mlxr-frame-tools frame-models OUTDIR [SteamVR rendermodels dir]
//
// writes OUTDIR/frame_controller_left.model and frame_controller_right.model (and removes the vertex
// coloured frame_controller_{left,right}.room an older version wrote there). Debugging knobs:
// MLXR_FRAME_MODEL_TRIANGLES=N simplifies each hand toward N triangles with the quadric collapse (0 or
// unset: every triangle); MLXR_FRAME_MODEL_TEXTURE=N scales the textures to N x N (area averaging; 0 or
// unset: as shipped).
//
// The file (little endian, every field 4 bytes; rooms/room_gpu.c reads it, tests/frame-models checks it):
//   header      'MXFM', version 2, vertexCount, indexCount, componentCount, texWidth, texHeight, flags 0
//   components  componentCount records of 208 bytes: name (32, NUL padded), input path (32, NUL padded),
//               firstIndex, indexCount, motion type (0 none, 1 translate, 2 rotate, 3 joystick, 4 d-pad),
//               0, then 32 floats of motion
//   vertices    vertexCount x 12 floats: position 3, normal 3, tangent 4 (w: bitangent sign), uv 2
//   indices     indexCount uint32, triangles
//   textures    texWidth x texHeight RGBA8 rows from the top: colour (sRGB rgb, linear AO a), then
//               surface (normal rgb, OpenGL green, roughness a)
#pragma once

#include <array>
#include <string>
#include <vector>

#include "json.h"

namespace mlxr {
namespace framemodels {

constexpr const char* kRenderModels = "/opt/steamvr/drivers/frame_controller/resources/rendermodels";

typedef std::array<double, 3> Vec;
struct Corner { Vec pos; double uv[2]; Vec n; };
typedef std::array<Corner, 3> Tri;

// rotate_xyz (degrees), X then Y then Z, as a 3x3 matrix (rows)
void eulerXyz(const Vec& degrees, double out[3][3]);

// An OBJ's triangles (n-gons as fans).
std::vector<Tri> readObj(const std::string& text);

// Welds corners into vertices with a tangent frame (Lengyel). verts: 12 floats each, as written.
void buildVertices(const std::vector<Tri>& tris, unsigned firstVertex, std::vector<std::array<float, 12>>& verts, std::vector<unsigned>& indices);

// Quadric error collapse down to about `target` triangles (debugging only).
std::vector<Tri> simplify(const std::vector<Tri>& tris, size_t target);

struct Image { int w = 0, h = 0; std::vector<unsigned char> rgb; };
Image scaleArea(const Image& src, int w, int h);

struct Convert { std::string bytes; size_t triangles = 0, full = 0, vertices = 0, components = 0; int texW = 0, texH = 0; };
// One hand's file. Throws std::runtime_error with the reason.
Convert convertHand(const std::string& hand, const std::string& rendermodels, size_t triangleBudget, int texture);

int run(const std::vector<std::string>& args);

}  // namespace framemodels
}  // namespace mlxr
