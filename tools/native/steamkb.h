// Moonlight XR for Frame: Steam's own keyboard for typing to the PC, for the client. GPLv3.
// See steamkb.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace mlxr {
namespace steamkb {

extern const char* const kOverlayKey;

// Where the keyboard goes for a head there (3 rows of 4, as OpenVR's): in front of it and below, facing it
void placeFor(const float head[3][4], float out[3][4]);
// What a key of X's types, as Steam's keyboard writes it to an overlay: UTF-8, or \b \n \t and escapes
std::string keysymText(unsigned long keysym, uint32_t (*toUtf32)(uint32_t));
std::string hexOf(const char* bytes, size_t n);

int run(const std::vector<std::string>& args);

}  // namespace steamkb
}  // namespace mlxr
