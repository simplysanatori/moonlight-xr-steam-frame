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
// The Windows key code of a key of X's that types no character, 0 for the others
int keysymKey(unsigned long keysym);
// Which modifiers an X event's state holds: 1 Shift, 2 Ctrl, 4 Alt, 8 Win, as the client's
int stateMods(unsigned state);
// The character of a shortcut's key: small when only Caps Lock made it a capital, or Ctrl+C would reach the PC as
// Ctrl+Shift+C (flatui_char_key takes a capital for one with Shift)
char chordChar(char c, unsigned state);
std::string hexOf(const char* bytes, size_t n);

// Steam opens its keyboard on the app's overlay page and brings the dashboard up for it, often twice. A dashboard
// that comes up in the first seconds is closed at once; one that was open before, or opens later, is the user's.
struct DashWatch {
    bool armed = false;
    int tries = 0;
    double until = 0, last = 0;
    void start(bool open, double now);
    bool close(bool open, double now);   // whether to close it now
};

// A keyboard in place of Steam's that was hidden on the keyboard itself: up once, and away for a moment. The
// dashboard over it is no hiding
struct AwayWatch {
    bool was = false;
    double since = -1;
    bool away(bool visible, bool dashboard, double now);
};

int run(const std::vector<std::string>& args);

}  // namespace steamkb
}  // namespace mlxr
