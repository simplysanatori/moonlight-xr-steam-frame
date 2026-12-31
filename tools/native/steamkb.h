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

// Steam opens its keyboard on the app's overlay page and brings the dashboard up for it. A dashboard that comes up
// in the first seconds is closed, three times at the most; one that was open before, or opens later, is the user's.
// Not before the keyboard is up: closed sooner, Full Keyboard never came (2026-12-30)
struct DashWatch {
    bool armed = false;
    int tries = 0;
    double until = 0, last = 0, up = -1;
    void start(bool open, double now);
    bool close(bool open, int keyboard, double now);   // whether to close it now. keyboard: up 1, not yet 0, not known -1
};

// Whether a keyboard that was up has gone: away for a moment. The dashboard over it is no going
struct AwayWatch {
    bool was = false;
    double since = -1;
    bool away(bool visible, bool dashboard, double now, double after);
};

int run(const std::vector<std::string>& args);

}  // namespace steamkb
}  // namespace mlxr
