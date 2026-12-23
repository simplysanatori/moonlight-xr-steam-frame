// Moonlight XR Native (lane steamkb-160): what Steam's keyboard sends, as text and keys. Its events carry
// up to 7 bytes of UTF-8 each (openvr.h VREvent_Keyboard_t), with Backspace, Tab and Enter as control
// characters and the arrows as ANSI escapes. A character or an escape cut in two by that is put back
// together here, so the PC never gets half of one. GPLv3.
#ifndef MLXR_XR_KBTEXT_H
#define MLXR_XR_KBTEXT_H

// The Windows key codes it answers with
#define KBT_VK_BACK 0x08
#define KBT_VK_TAB 0x09
#define KBT_VK_ENTER 0x0D
#define KBT_VK_ESC 0x1B
#define KBT_VK_END 0x23
#define KBT_VK_HOME 0x24
#define KBT_VK_LEFT 0x25
#define KBT_VK_UP 0x26
#define KBT_VK_RIGHT 0x27
#define KBT_VK_DOWN 0x28
#define KBT_VK_DELETE 0x2E

#define KBT_RUN 256

typedef struct {
    unsigned char held[8];   // the start of a character or an escape whose rest hasn't come
    int heldLen;
    char run[KBT_RUN];       // whole characters not handed on yet
    int runLen;
    int lastCr;              // the last character was \r: a \n after it is the same Enter
    int dropped;             // bytes that were no UTF-8 and no key, for the log
} KbText;

// vk is a key to press and let go of, or 0 for text (whole characters, NUL ended)
typedef void (*KbTextOut)(void* user, int vk, const char* text);

void kbTextReset(KbText* t);
void kbTextFeed(KbText* t, const char* bytes, int n, KbTextOut out, void* user);
// The end of what came together: the text goes on. idle: nothing came at all this time, so an Esc held in
// case it was an arrow's start is an Esc. Half a character stays held.
void kbTextEnd(KbText* t, int idle, KbTextOut out, void* user);

#endif
