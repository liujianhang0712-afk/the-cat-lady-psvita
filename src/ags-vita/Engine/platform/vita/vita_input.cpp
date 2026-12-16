//=============================================================================
//
// Adventure Game Studio (AGS) - PlayStation Vita port
//
// Vita input mapping for The Cat Lady.
//
// DESIGN
// ------
// The Cat Lady is a keyboard-driven adventure game (Left/Right to walk,
// Up to interact, Down for inventory, Enter to confirm, Esc for menu,
// Space to advance/confirm, F1-F4 quick save, F5-F8 quick load).
//
// Front touchscreen natively feeds AGS touch-to-mouse emulation via SDL2
// (rear touchpad is ignored in sys_events.cpp). No virtual mouse cursor
// is driven by the sticks or D-pad.
//
// CRITICAL AGS DETAIL
// -------------------
// AGS scripts read keyboard input in TWO ways:
//   1. Event callbacks (on_key_press) via SDL_KEYDOWN / SDL_TEXTINPUT events.
//   2. Held-key polling (IsKeyPressed) via ags_iskeydown() -> SDL_GetKeyboardState.
// SDL_PushEvent(SDL_KEYDOWN) does NOT update SDL_GetKeyboardState(), so on a
// device without a physical keyboard IsKeyPressed() would always return false.
// We therefore BOTH push clean SDL keyboard events on edge transitions AND
// maintain a live held-key table queried by ags_iskeydown() via IsKeyDown().
//
// BUTTON LAYOUT (D-004 / D-007)
// -----------------------------
//   D-pad / Left Stick : Up / Down / Left / Right arrow keys
//   Cross (X)          : Return (Confirm / Interact)
//   Circle (O)         : Escape (Cancel / Menu)
//   Square             : Escape (Cancel / Skip)
//   Start              : Escape (Menu / Skip)
//   Triangle           : Space  (Alternate confirm / Advance)
//   Select + L         : F1     (Quick Save - combo prevents accidental press)
//   Select + R         : F5     (Quick Load - combo prevents accidental press)
//   L (alone)          : PageUp
//   R (alone)          : PageDown
//
//=============================================================================
#include "platform/platform.h"

#if AGS_PLATFORM_OS_VITA

#include <cstring>

#include <SDL.h>
#include <psp2/ctrl.h>

#include "ac/gui.h"
#include "ac/keycode.h"
#include "ac/sys_events.h"
#include "gui/guitextbox.h"
#include "platform/base/sys_main.h"

namespace AGS
{
namespace Engine
{
namespace VitaInput
{

// Hysteresis thresholds on normalized stick axes [-1, 1] prevent jittering
// double-triggers when navigating menus with the analog stick.
static const float kStickEngage  = 0.45f;
static const float kStickRelease = 0.30f;

enum LogicalKey
{
    kKeyUp = 0,
    kKeyDown,
    kKeyLeft,
    kKeyRight,
    kKeyReturn,
    kKeyEscape,
    kKeySpace,
    kKeyF1,
    kKeyF5,
    kKeyPageUp,
    kKeyPageDown,
    kKeyCount
};

struct KeySpec
{
    eAGSKeyCode  agsCode;
    SDL_Scancode scancode;
    SDL_Keycode  sym;
    char         textChar; // non-zero if printable ASCII (also emits SDL_TEXTINPUT)
};

static const KeySpec kKeySpecs[kKeyCount] = {
    { eAGSKeyCodeUpArrow,    SDL_SCANCODE_UP,       SDLK_UP,       0   },
    { eAGSKeyCodeDownArrow,  SDL_SCANCODE_DOWN,     SDLK_DOWN,     0   },
    { eAGSKeyCodeLeftArrow,  SDL_SCANCODE_LEFT,     SDLK_LEFT,     0   },
    { eAGSKeyCodeRightArrow, SDL_SCANCODE_RIGHT,    SDLK_RIGHT,    0   },
    { eAGSKeyCodeReturn,     SDL_SCANCODE_RETURN,   SDLK_RETURN,   0   },
    { eAGSKeyCodeEscape,     SDL_SCANCODE_ESCAPE,   SDLK_ESCAPE,   0   },
    { eAGSKeyCodeSpace,      SDL_SCANCODE_SPACE,    SDLK_SPACE,    ' ' },
    { eAGSKeyCodeF1,         SDL_SCANCODE_F1,       SDLK_F1,       0   },
    { eAGSKeyCodeF5,         SDL_SCANCODE_F5,       SDLK_F5,       0   },
    { eAGSKeyCodePageUp,     SDL_SCANCODE_PAGEUP,   SDLK_PAGEUP,   0   },
    { eAGSKeyCodePageDown,   SDL_SCANCODE_PAGEDOWN, SDLK_PAGEDOWN, 0   },
};

struct VitaInputState
{
    bool initialized = false;
    bool stickDir[4] = { false, false, false, false }; // Up, Down, Left, Right
    bool keyDown[kKeyCount] = {};
    bool wasImeOpen = false;
    bool selectWasDown = false;
    Uint32 imeCloseTick = 0;
    AGS::Common::GUITextBox *lastActiveTextBox = nullptr;
};

static VitaInputState g_state;

static void push_key_event(const KeySpec &spec, bool down)
{
    SDL_Event e;
    memset(&e, 0, sizeof(e));
    e.type               = down ? SDL_KEYDOWN : SDL_KEYUP;
    e.key.timestamp      = SDL_GetTicks();
    e.key.state          = down ? SDL_PRESSED : SDL_RELEASED;
    e.key.repeat         = 0;
    e.key.keysym.scancode = spec.scancode;
    e.key.keysym.sym     = spec.sym;
    e.key.keysym.mod     = KMOD_NONE;
    SDL_PushEvent(&e);

    // Printable ASCII keys (like Space) require SDL_TEXTINPUT in AGS's
    // legacy ("old") key-handling mode to reach on_key_press().
    if (down && spec.textChar != 0)
    {
        SDL_Event te;
        memset(&te, 0, sizeof(te));
        te.type           = SDL_TEXTINPUT;
        te.text.timestamp = e.key.timestamp;
        te.text.text[0]   = spec.textChar;
        te.text.text[1]   = '\0';
        SDL_PushEvent(&te);
    }
}

static bool update_stick_axis(bool was_active, float v, bool positive_dir)
{
    const float mag = positive_dir ? v : -v;
    if (was_active)
        return mag >= kStickRelease;
    return mag >= kStickEngage;
}

bool Init()
{
    if (g_state.initialized)
        return true;

    // Disable rear touchpad polling in SDL2 so gripping the Vita never
    // produces stray touch clicks. Front touch remains active.
    SDL_setenv("VITA_DISABLE_TOUCH_BACK", "1", 1);

    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    memset(&g_state, 0, sizeof(g_state));
    g_state.initialized = true;
    return true;
}

void Shutdown()
{
    memset(&g_state, 0, sizeof(g_state));
}

void Reset()
{
    if (!g_state.initialized)
        return;
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    memset(g_state.stickDir, 0, sizeof(g_state.stickDir));
    memset(g_state.keyDown, 0, sizeof(g_state.keyDown));
}

bool IsKeyDown(eAGSKeyCode ags_key)
{
    if (!g_state.initialized)
        return false;

    for (int i = 0; i < kKeyCount; ++i)
    {
        if (kKeySpecs[i].agsCode == ags_key)
            return g_state.keyDown[i];
    }
    return false;
}

void Poll()
{
    if (!g_state.initialized)
        return;

    SceCtrlData pad;
    memset(&pad, 0, sizeof(pad));
    if (sceCtrlPeekBufferPositive(0, &pad, 1) < 0)
        return;

    // Manage PS Vita native on-screen keyboard (SceImeDialog) for GUITextBox
    // controls (e.g. Save Game name entry).
    SDL_Window *win = sys_get_window();
    const bool imeOpen = (win != nullptr) && (SDL_IsScreenKeyboardShown(win) == SDL_TRUE);
    if (imeOpen)
    {
        // Suppress all gamepad input to the game while the OS keyboard is active
        // so D-pad / Cross / Circle never leak into the menu behind it.
        memset(g_state.stickDir, 0, sizeof(g_state.stickDir));
        memset(g_state.keyDown, 0, sizeof(g_state.keyDown));
        g_state.wasImeOpen = true;
        g_state.selectWasDown = (pad.buttons & SCE_CTRL_SELECT) != 0;
        return;
    }

    const Uint32 nowTick = SDL_GetTicks();
    if (g_state.wasImeOpen)
    {
        g_state.wasImeOpen = false;
        g_state.imeCloseTick = nowTick;
    }

    AGS::Common::GUITextBox *activeTb = gui_get_active_textbox();
    const bool selectNow = (pad.buttons & SCE_CTRL_SELECT) != 0;
    const bool lHeldNow  = (pad.buttons & SCE_CTRL_LTRIGGER) != 0;
    const bool rHeldNow  = (pad.buttons & SCE_CTRL_RTRIGGER) != 0;
    const bool selectTap = selectNow && !g_state.selectWasDown && !lHeldNow && !rHeldNow;
    g_state.selectWasDown = selectNow;

    if (activeTb != nullptr)
    {
        // Auto-open OS keyboard once when a text box becomes active, or
        // manually re-open it when the user taps Select while it's active.
        const bool newlyActive = (activeTb != g_state.lastActiveTextBox);
        g_state.lastActiveTextBox = activeTb;
        if (newlyActive || selectTap)
        {
            SDL_StartTextInput();
            memset(g_state.stickDir, 0, sizeof(g_state.stickDir));
            memset(g_state.keyDown, 0, sizeof(g_state.keyDown));
            g_state.wasImeOpen = true;
            return;
        }
    }
    else
    {
        g_state.lastActiveTextBox = nullptr;
        if (SDL_IsTextInputActive() == SDL_TRUE)
        {
            SDL_StopTextInput();
        }
    }

    // Brief cooldown right after closing the Vita OS keyboard so releasing
    // Cross/Circle doesn't immediately trigger an extra in-game confirm/cancel.
    if (g_state.imeCloseTick != 0 && (nowTick - g_state.imeCloseTick) < 250u)
    {
        memset(g_state.stickDir, 0, sizeof(g_state.stickDir));
        memset(g_state.keyDown, 0, sizeof(g_state.keyDown));
        return;
    }
    g_state.imeCloseTick = 0;

    // Left stick normalized to [-1, 1] with hysteresis
    const float lx = (static_cast<float>(pad.lx) - 128.0f) / 127.0f;
    const float ly = (static_cast<float>(pad.ly) - 128.0f) / 127.0f;
    g_state.stickDir[0] = update_stick_axis(g_state.stickDir[0], ly, false); // Up
    g_state.stickDir[1] = update_stick_axis(g_state.stickDir[1], ly, true);  // Down
    g_state.stickDir[2] = update_stick_axis(g_state.stickDir[2], lx, false); // Left
    g_state.stickDir[3] = update_stick_axis(g_state.stickDir[3], lx, true);  // Right

    const unsigned int b = pad.buttons;
    const bool selectHeld = (b & SCE_CTRL_SELECT) != 0;
    const bool lHeld      = (b & SCE_CTRL_LTRIGGER) != 0;
    const bool rHeld      = (b & SCE_CTRL_RTRIGGER) != 0;

    bool nextDown[kKeyCount] = {};
    nextDown[kKeyUp]       = ((b & SCE_CTRL_UP)    != 0) || g_state.stickDir[0];
    nextDown[kKeyDown]     = ((b & SCE_CTRL_DOWN)  != 0) || g_state.stickDir[1];
    nextDown[kKeyLeft]     = ((b & SCE_CTRL_LEFT)  != 0) || g_state.stickDir[2];
    nextDown[kKeyRight]    = ((b & SCE_CTRL_RIGHT) != 0) || g_state.stickDir[3];

    nextDown[kKeyReturn]   = (b & SCE_CTRL_CROSS) != 0;
    nextDown[kKeyEscape]   = ((b & (SCE_CTRL_CIRCLE | SCE_CTRL_SQUARE | SCE_CTRL_START)) != 0);
    nextDown[kKeySpace]    = (b & SCE_CTRL_TRIANGLE) != 0;

    // Combo keys: Select + L = F1 (quick save), Select + R = F5 (quick load).
    // Suppress plain L/R PageUp/PageDown while Select is held.
    nextDown[kKeyF1]       = selectHeld && lHeld;
    nextDown[kKeyF5]       = selectHeld && rHeld;
    nextDown[kKeyPageUp]   = !selectHeld && lHeld;
    nextDown[kKeyPageDown] = !selectHeld && rHeld;

    for (int i = 0; i < kKeyCount; ++i)
    {
        if (nextDown[i] != g_state.keyDown[i])
        {
            g_state.keyDown[i] = nextDown[i];
            push_key_event(kKeySpecs[i], nextDown[i]);
        }
    }
}

} // namespace VitaInput
} // namespace Engine
} // namespace AGS

#endif // AGS_PLATFORM_OS_VITA
