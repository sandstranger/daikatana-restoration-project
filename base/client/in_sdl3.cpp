/*
 * in_sdl3.cpp -- SDL3 keyboard, mouse and gamepad input backend.
 *
 * The legacy input API and command/movement logic remain intact.  Only the
 * device/event layer has been replaced with SDL3, so gameplay code continues
 * to see the original Quake key numbers and usercmd_t movement paths.
 */

#include <stdint.h>
#include <string.h>
#include <math.h>

#include <SDL3/SDL.h>

#include "client.h"
#include "dk_menu.h"
#include "dk_gce_main.h"
#include "input.h"

extern void AppActivate(int fActive, int minimize);

extern cvar_t* vid_fullscreen;

#define JOY_ABSOLUTE_AXIS   0x00000000U
#define JOY_RELATIVE_AXIS   0x00000010U
#define JOY_MAX_AXES        6
#define JOY_AXIS_X          0
#define JOY_AXIS_Y          1
#define JOY_AXIS_Z          2
#define JOY_AXIS_R          3
#define JOY_AXIS_U          4
#define JOY_AXIS_V          5

enum _ControlList
{
    AxisNada = 0,
    AxisForward,
    AxisLook,
    AxisSide,
    AxisTurn,
    AxisUp
};

static uint32_t dwAxisMap[JOY_MAX_AXES];
static uint32_t dwControlMap[JOY_MAX_AXES];
static uint32_t joy_raw_values[JOY_MAX_AXES];
static uint32_t *pdwRawValue[JOY_MAX_AXES];

cvar_t *in_mouse;
cvar_t *in_joystick;

cvar_t *joy_name;
cvar_t *joy_advanced;
cvar_t *joy_advaxisx;
cvar_t *joy_advaxisy;
cvar_t *joy_advaxisz;
cvar_t *joy_advaxisr;
cvar_t *joy_advaxisu;
cvar_t *joy_advaxisv;
cvar_t *joy_forwardthreshold;
cvar_t *joy_sidethreshold;
cvar_t *joy_pitchthreshold;
cvar_t *joy_yawthreshold;
cvar_t *joy_forwardsensitivity;
cvar_t *joy_sidesensitivity;
cvar_t *joy_pitchsensitivity;
cvar_t *joy_yawsensitivity;
cvar_t *joy_upthreshold;
cvar_t *joy_upsensitivity;

/* Modern gamepad layout (on by default on Android): left stick moves and strafes, right stick looks around (no
 * +mlook needed), the triggers are buttons, the menus are driven with the d-pad / left stick, A and B. With
 * joy_advanced 1 the old six-axis Win32 mapping above takes over again. */
cvar_t *joy_twinstick;
cvar_t *joy_deadzone;
cvar_t *joy_look_sensitivity;
cvar_t *joy_move_sensitivity;
cvar_t *joy_invert_y;

static bool joy_avail;
static bool joy_advancedinit;
static bool joy_haspov;
static uint32_t joy_oldbuttonstate;
static uint32_t joy_oldpovstate;
static int joy_numbuttons;

/* Every connected gamepad is read, as one: buttons pressed on any of them, each axis from the one pushed the
 * furthest. On Android the launcher's on-screen stick is a virtual gamepad of its own (it appears when the stick
 * is first touched) and a real pad can be there with it. */
#define JOY_MAX_GAMEPADS 8
static SDL_Gamepad *joy_gamepads[JOY_MAX_GAMEPADS];
static int joy_gamepad_count;
/* Devices SDL has no gamepad mapping for (gamecontrollerdb.txt can give them one): read as raw joysticks, their
 * buttons by hardware index in the order of joy_buttons, hat 0 as the d-pad, axes 0/1 the left stick and 2/3 the
 * right one. The names will not match the labels on the device: without a mapping nothing knows them. */
static SDL_Joystick *joy_raw[JOY_MAX_GAMEPADS];
static int joy_raw_count;

static SDL_Window *g_sdl_window;
static bool g_sdl_initialized;

static bool mouseactive;
static bool mouseinitialized;
qboolean in_appactive;
static int mouse_buttons = 3;
static int mouse_oldbuttonstate;
static int mouse_x;
static int mouse_y;
static int old_mouse_x;
static int old_mouse_y;
static int mx_accum;
static int my_accum;

qboolean mlooking;
cvar_t *m_filter;
cvar_t *v_centermove;
cvar_t *v_centerspeed;

static const SDL_GamepadButton joy_buttons[] =
{
    SDL_GAMEPAD_BUTTON_SOUTH,
    SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_BACK,
    SDL_GAMEPAD_BUTTON_GUIDE,
    SDL_GAMEPAD_BUTTON_START,
    SDL_GAMEPAD_BUTTON_LEFT_STICK,
    SDL_GAMEPAD_BUTTON_RIGHT_STICK,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_MISC1,
    SDL_GAMEPAD_BUTTON_MISC2,
    SDL_GAMEPAD_BUTTON_MISC3,
    SDL_GAMEPAD_BUTTON_MISC4,
    SDL_GAMEPAD_BUTTON_MISC5,
    SDL_GAMEPAD_BUTTON_MISC6
};

#define JOY_MAPPED_BUTTONS ((int)(sizeof(joy_buttons) / sizeof(joy_buttons[0])))

/* Gamepad inputs that become key events: the buttons above, the d-pad, the triggers and (in the menus only) the
 * left stick pushed in a direction. The key sent on a press is remembered, so that its release goes to the same
 * key even when the menu opened or closed in between. */
enum
{
    JOY_SLOT_DPAD_UP = JOY_MAPPED_BUTTONS,
    JOY_SLOT_DPAD_RIGHT,
    JOY_SLOT_DPAD_DOWN,
    JOY_SLOT_DPAD_LEFT,
    JOY_SLOT_LEFT_TRIGGER,
    JOY_SLOT_RIGHT_TRIGGER,
    JOY_SLOT_STICK_UP,
    JOY_SLOT_STICK_RIGHT,
    JOY_SLOT_STICK_DOWN,
    JOY_SLOT_STICK_LEFT,
    JOY_SLOTS
};

#define JOY_TRIGGER_PRESS   16384   /* half way down (SDL triggers go 0..32767) */
#define JOY_STICK_MENU      0.6f    /* how far the left stick goes to step through a menu */
#define JOY_REPEAT_DELAY    400     /* ms, then a key repeats in the menus like a held keyboard key */
#define JOY_REPEAT_INTERVAL 120

static unsigned IN_EventTime(void);

static int joy_sent_key[JOY_SLOTS];
static unsigned joy_press_time[JOY_SLOTS];
static unsigned joy_repeat_time[JOY_SLOTS];
static bool joy_default_binds_applied;

/* key events of the buttons in the game: what the Win32 joystick code sent (K_JOY1-4 and K_AUX), the triggers
 * on two free AUX keys; Start is always Escape (the menu) */
static int IN_GamepadGameKey(int slot)
{
    if (slot < JOY_MAPPED_BUTTONS)
    {
        if (joy_buttons[slot] == SDL_GAMEPAD_BUTTON_START)
            return K_ESCAPE;
        return (slot < 4) ? (K_JOY1 + slot) : (K_AUX1 + slot);
    }
    switch (slot)
    {
    case JOY_SLOT_DPAD_UP:       return K_AUX29;
    case JOY_SLOT_DPAD_RIGHT:    return K_AUX30;
    case JOY_SLOT_DPAD_DOWN:     return K_AUX31;
    case JOY_SLOT_DPAD_LEFT:     return K_AUX32;
    case JOY_SLOT_LEFT_TRIGGER:  return K_AUX27;
    case JOY_SLOT_RIGHT_TRIGGER: return K_AUX28;
    default:                     return 0;     // the stick moves the player in the game
    }
}

// in the menus and the console: arrows, A is Enter, B / Back / Start leave
static int IN_GamepadMenuKey(int slot)
{
    if (slot < JOY_MAPPED_BUTTONS)
    {
        switch (joy_buttons[slot])
        {
        case SDL_GAMEPAD_BUTTON_SOUTH: return K_ENTER;
        case SDL_GAMEPAD_BUTTON_EAST:
        case SDL_GAMEPAD_BUTTON_BACK:
        case SDL_GAMEPAD_BUTTON_START: return K_ESCAPE;
        default:                       return IN_GamepadGameKey(slot);
        }
    }
    switch (slot)
    {
    case JOY_SLOT_DPAD_UP:
    case JOY_SLOT_STICK_UP:      return K_UPARROW;
    case JOY_SLOT_DPAD_RIGHT:
    case JOY_SLOT_STICK_RIGHT:   return K_RIGHTARROW;
    case JOY_SLOT_DPAD_DOWN:
    case JOY_SLOT_STICK_DOWN:    return K_DOWNARROW;
    case JOY_SLOT_DPAD_LEFT:
    case JOY_SLOT_STICK_LEFT:    return K_LEFTARROW;
    default:                     return IN_GamepadGameKey(slot);
    }
}

static void IN_GamepadMenuCursor(unsigned now);

static bool IN_GamepadDrivesMenu(void)
{
    return cls.key_dest == key_menu || cls.key_dest == key_console;
}

static bool IN_GamepadSlotRepeats(int key)
{
    return key == K_UPARROW || key == K_DOWNARROW || key == K_LEFTARROW || key == K_RIGHTARROW;
}

// what the gamepad keys do when nothing is bound to them (the game's own keys menu rebinds them); force: bind
// them whatever they had
static void IN_ApplyDefaultGamepadBinds(bool force)
{
    static const struct
    {
        SDL_GamepadButton button;
        const char *command;
    } button_binds[] =
    {
        { SDL_GAMEPAD_BUTTON_SOUTH,          "+moveup" },
        { SDL_GAMEPAD_BUTTON_EAST,           "+movedown" },
        { SDL_GAMEPAD_BUTTON_WEST,           "+use" },
        { SDL_GAMEPAD_BUTTON_NORTH,          "hud_cycle" },
        { SDL_GAMEPAD_BUTTON_BACK,           "scoreboard" },
        { SDL_GAMEPAD_BUTTON_LEFT_STICK,     "+speed" },
        { SDL_GAMEPAD_BUTTON_RIGHT_STICK,    "centerview" },
        { SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,  "weapprev" },
        { SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "weapnext" },
    };
    static const struct
    {
        int slot;
        const char *command;
    } slot_binds[] =
    {
        { JOY_SLOT_DPAD_UP,       "hud_use" },
        { JOY_SLOT_DPAD_RIGHT,    "hud_next" },
        { JOY_SLOT_DPAD_DOWN,     "sidekick_swap" },
        { JOY_SLOT_DPAD_LEFT,     "hud_prev" },
        { JOY_SLOT_LEFT_TRIGGER,  "+speed" },
        { JOY_SLOT_RIGHT_TRIGGER, "+attack" },
    };
    int i;
    int slot;

    for (i = 0; i < (int)(sizeof(button_binds) / sizeof(button_binds[0])); i++)
    {
        for (slot = 0; slot < JOY_MAPPED_BUTTONS; slot++)
        {
            if (joy_buttons[slot] != button_binds[i].button)
                continue;
            const int key = IN_GamepadGameKey(slot);
            if (key && (force || !keybindings[key] || !keybindings[key][0]))
                Key_SetBinding(key, button_binds[i].command);
        }
    }
    for (i = 0; i < (int)(sizeof(slot_binds) / sizeof(slot_binds[0])); i++)
    {
        const int key = IN_GamepadGameKey(slot_binds[i].slot);
        if (key && (force || !keybindings[key] || !keybindings[key][0]))
            Key_SetBinding(key, slot_binds[i].command);
    }
}

#ifdef __ANDROID__
/* The launcher's on-screen buttons send the game's own keys (data/default_keys.cfg; its Daikatana layout,
 * DaikatanaControlsLayout.kt): a keyboard and the game's key menu mean the same. These are bound once, the first
 * time the game runs on Android (in_android_defaults, saved with the config), together with the gamepad's keys and
 * free look for the touch camera: afterwards the game's own menus change them for good.
 * Version 2: version 1 had moved them onto other keys (e use, q swap, Tab/[/]/Enter the HUD, F1-F5 the sidekicks,
 * x the scoreboard): over the game's weapon keys (q, e, the wheel the other way round) and its save and load (F2,
 * F3). Those keys get their meanings back; default_keys.cfg's [ ] (inv_prev, inv_next) and k (hud_previous) name
 * commands the game no longer has: [ ] and k the HUD's. */
#define IN_ANDROID_DEFAULTS_VERSION 2

static void IN_ApplyAndroidDefaults(void)
{
    static const struct
    {
        int key;
        const char *command;
    } touch_binds[] =
    {
        // the layout's buttons
        { K_CTRL,       "+attack" },
        { K_SPACE,      "+moveup" },
        { 'c',          "+movedown" },
        { K_ENTER,      "+use" },
        { K_SHIFT,      "+speed" },
        { K_MWHEELDOWN, "weapnext" },
        { K_MWHEELUP,   "weapprev" },
        { '1',          "weapon_select_1" },
        { '2',          "weapon_select_2" },
        { '3',          "weapon_select_3" },
        { '4',          "weapon_select_4" },
        { '5',          "weapon_select_5" },
        { '6',          "weapon_select_6" },
        { '7',          "weapon_select_7" },
        { 'o',          "hud_cycle" },
        { 'k',          "hud_prev" },
        { 'l',          "hud_next" },
        { ';',          "hud_use" },
        { 'p',          "sidekick_swap" },
        { 'f',          "sidekick_come" },
        { 'v',          "sidekick_stay" },
        { 'm',          "sidekick_attack" },
        { 'g',          "sidekick_get" },
        // (default_keys.cfg binds it, then gives the key to noclip: the cheat stays in the console)
        { 'n',          "sidekick_backoff" },
        { K_TAB,        "scoreboard" },
        { K_F2,         "save" },
        { K_F3,         "load" },
        // version 1's keys, back to the game's
        { 'e',          "weapprev" },
        { 'q',          "weapnext" },
        { '[',          "hud_prev" },
        { ']',          "hud_next" },
        { 'x',          "" },
        { K_F1,         "" },
        { K_F4,         "" },
        { K_F5,         "" },
    };
    cvar_t *applied = Cvar_Get("in_android_defaults", "0", CVAR_ARCHIVE);
    int i;

    if (applied->value >= IN_ANDROID_DEFAULTS_VERSION)
    {
        IN_ApplyDefaultGamepadBinds(false);
        return;
    }

    for (i = 0; i < (int)(sizeof(touch_binds) / sizeof(touch_binds[0])); i++)
        Key_SetBinding(touch_binds[i].key, touch_binds[i].command);
    IN_ApplyDefaultGamepadBinds(true);
    // the touch camera and the right stick look up and down without +mlook
    Cvar_SetValue("freelook", 1);
    Cvar_SetValue("in_android_defaults", IN_ANDROID_DEFAULTS_VERSION);
}
#endif

static void IN_ReleaseGamepadKeys(void)
{
    int i;

    for (i = 0; i < JOY_SLOTS; i++)
    {
        if (joy_sent_key[i])
            Key_Event(joy_sent_key[i], false, IN_EventTime());
        joy_sent_key[i] = 0;
    }
}

static unsigned IN_EventTime(void)
{
    /* Key_Event timestamps must use the same clock as sys_frame_time. */
    return Sys_Milliseconds();
}

static int IN_MapScancode(SDL_Scancode scancode)
{
    if (scancode >= SDL_SCANCODE_A && scancode <= SDL_SCANCODE_Z)
        return 'a' + ((int)scancode - (int)SDL_SCANCODE_A);

    if (scancode >= SDL_SCANCODE_1 && scancode <= SDL_SCANCODE_9)
        return '1' + ((int)scancode - (int)SDL_SCANCODE_1);

    switch (scancode)
    {
    case SDL_SCANCODE_0: return '0';
    case SDL_SCANCODE_MINUS: return '-';
    case SDL_SCANCODE_EQUALS: return '=';
    case SDL_SCANCODE_LEFTBRACKET: return '[';
    case SDL_SCANCODE_RIGHTBRACKET: return ']';
    case SDL_SCANCODE_SEMICOLON: return ';';
    case SDL_SCANCODE_APOSTROPHE: return '\'';
    case SDL_SCANCODE_GRAVE: return '`';
    case SDL_SCANCODE_BACKSLASH:
    case SDL_SCANCODE_NONUSBACKSLASH: return '\\';
    case SDL_SCANCODE_COMMA: return ',';
    case SDL_SCANCODE_PERIOD: return '.';
    case SDL_SCANCODE_SLASH: return '/';
    case SDL_SCANCODE_KP_MULTIPLY: return '*';
    case SDL_SCANCODE_SPACE: return K_SPACE;
    case SDL_SCANCODE_TAB: return K_TAB;
    case SDL_SCANCODE_RETURN: return K_ENTER;
    case SDL_SCANCODE_ESCAPE: return K_ESCAPE;
    case SDL_SCANCODE_BACKSPACE: return K_BACKSPACE;
    case SDL_SCANCODE_UP: return K_UPARROW;
    case SDL_SCANCODE_DOWN: return K_DOWNARROW;
    case SDL_SCANCODE_LEFT: return K_LEFTARROW;
    case SDL_SCANCODE_RIGHT: return K_RIGHTARROW;
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT: return K_ALT;
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL: return K_CTRL;
    case SDL_SCANCODE_LSHIFT:
    case SDL_SCANCODE_RSHIFT: return K_SHIFT;
    case SDL_SCANCODE_F1: return K_F1;
    case SDL_SCANCODE_F2: return K_F2;
    case SDL_SCANCODE_F3: return K_F3;
    case SDL_SCANCODE_F4: return K_F4;
    case SDL_SCANCODE_F5: return K_F5;
    case SDL_SCANCODE_F6: return K_F6;
    case SDL_SCANCODE_F7: return K_F7;
    case SDL_SCANCODE_F8: return K_F8;
    case SDL_SCANCODE_F9: return K_F9;
    case SDL_SCANCODE_F10: return K_F10;
    case SDL_SCANCODE_F11: return K_F11;
    case SDL_SCANCODE_F12: return K_F12;
    case SDL_SCANCODE_PAUSE: return K_PAUSE;
    case SDL_SCANCODE_INSERT: return K_INS;
    case SDL_SCANCODE_DELETE: return K_DEL;
    case SDL_SCANCODE_HOME: return K_HOME;
    case SDL_SCANCODE_END: return K_END;
    case SDL_SCANCODE_PAGEUP: return K_PGUP;
    case SDL_SCANCODE_PAGEDOWN: return K_PGDN;
    case SDL_SCANCODE_KP_7: return K_KP_HOME;
    case SDL_SCANCODE_KP_8: return K_KP_UPARROW;
    case SDL_SCANCODE_KP_9: return K_KP_PGUP;
    case SDL_SCANCODE_KP_4: return K_KP_LEFTARROW;
    case SDL_SCANCODE_KP_5: return K_KP_5;
    case SDL_SCANCODE_KP_6: return K_KP_RIGHTARROW;
    case SDL_SCANCODE_KP_1: return K_KP_END;
    case SDL_SCANCODE_KP_2: return K_KP_DOWNARROW;
    case SDL_SCANCODE_KP_3: return K_KP_PGDN;
    case SDL_SCANCODE_KP_ENTER: return K_KP_ENTER;
    case SDL_SCANCODE_KP_0: return K_KP_INS;
    case SDL_SCANCODE_KP_PERIOD: return K_KP_DEL;
    case SDL_SCANCODE_KP_DIVIDE: return K_KP_SLASH;
    case SDL_SCANCODE_KP_MINUS: return K_KP_MINUS;
    case SDL_SCANCODE_KP_PLUS: return K_KP_PLUS;
    default: break;
    }

    return 0;
}

static void IN_KeyEvent(const SDL_KeyboardEvent *event)
{
    int key;

    if (event == NULL)
        return;

    key = IN_MapScancode(event->scancode);
    if (!key)
        return;

    if (event->down && event->scancode == SDL_SCANCODE_RETURN &&
        (event->mod & SDL_KMOD_ALT))
    {
        if (vid_fullscreen != NULL)
            Cvar_SetValue("vid_fullscreen", !vid_fullscreen->value);
        return;
    }

    Key_Event(key, event->down ? true : false, IN_EventTime());
}

void IN_MLookDown(void)
{
    mlooking = true;
}

void IN_MLookUp(void)
{
    mlooking = false;
    if (!freelook->value && lookspring->value)
        IN_CenterView();
}

static int IN_GamepadDeviceCount(void)
{
    return joy_gamepad_count + joy_raw_count;
}

/* Whether gamepads are opened and read. On Android always: the launcher's on-screen sticks are a virtual gamepad
 * (attached when a stick is first touched) and a pad connected to the phone is meant to work at once; in_joystick
 * comes from daikatana.cfg, read before the input starts, where a PC install has it at 0 (the PC default), and the
 * joystick menu sets it too: either turned the on-screen sticks off. Elsewhere in_joystick. */
static bool IN_GamepadsEnabled(void)
{
#ifdef __ANDROID__
    return true;
#else
    return in_joystick != NULL && in_joystick->value != 0.0f;
#endif
}

// what the open devices were last made to match (IN_SyncGamepads); -1: nothing yet
static int joy_sync_enabled = -1;
#ifdef __ANDROID__
static int joy_sync_onscreen = -1;
#endif

static void IN_ResetGamepadState(void)
{
    int i;

    joy_oldbuttonstate = 0;
    joy_oldpovstate = 0;
    joy_avail = IN_GamepadDeviceCount() > 0;
    joy_haspov = joy_avail;
    joy_numbuttons = joy_avail ? JOY_MAPPED_BUTTONS : 0;
    for (i = 0; i < JOY_MAX_AXES; i++)
        joy_raw_values[i] = 32768;
}

// all of them (shutdown, in_joystick 0)
static void IN_CloseGamepad(void)
{
    int i;

    IN_ReleaseGamepadKeys();
    for (i = 0; i < joy_gamepad_count; i++)
        SDL_CloseGamepad(joy_gamepads[i]);
    for (i = 0; i < joy_raw_count; i++)
        SDL_CloseJoystick(joy_raw[i]);
    joy_gamepad_count = 0;
    joy_raw_count = 0;
    IN_ResetGamepadState();
}

static bool IN_GamepadDeviceOpen(SDL_JoystickID instance_id)
{
    int i;

    for (i = 0; i < joy_gamepad_count; i++)
    {
        if (SDL_GetGamepadID(joy_gamepads[i]) == instance_id)
            return true;
    }
    for (i = 0; i < joy_raw_count; i++)
    {
        if (SDL_GetJoystickID(joy_raw[i]) == instance_id)
            return true;
    }
    return false;
}

#ifdef __ANDROID__
/* With the launcher's on-screen controls on, only its virtual gamepad (the on-screen sticks) is read; with them
 * hidden, the real pads (as DOOM64-EX-Plus-Enhanced does). */
static bool IN_GamepadAllowed(SDL_JoystickID instance_id)
{
    return !DK_Android_OnScreenControlsEnabled() || SDL_IsJoystickVirtual(instance_id);
}
#endif

// a gamepad SDL has a mapping for, or a raw joystick when it has none
static bool IN_OpenGamepadByID(SDL_JoystickID instance_id)
{
    const char *name = NULL;

    if (IN_GamepadDeviceOpen(instance_id))
        return true;
#ifdef __ANDROID__
    if (!IN_GamepadAllowed(instance_id))
        return false;
#endif
    if (IN_GamepadDeviceCount() >= JOY_MAX_GAMEPADS)
        return false;

    if (SDL_IsGamepad(instance_id))
    {
        SDL_Gamepad *gamepad = SDL_OpenGamepad(instance_id);
        if (gamepad == NULL)
            return false;
        joy_gamepads[joy_gamepad_count++] = gamepad;
        name = SDL_GetGamepadName(gamepad);
    }
    else
    {
        SDL_Joystick *joystick = SDL_OpenJoystick(instance_id);
        if (joystick == NULL)
            return false;
        joy_raw[joy_raw_count++] = joystick;
        name = SDL_GetJoystickName(joystick);
    }

    if (IN_GamepadDeviceCount() == 1)
    {
        IN_ResetGamepadState();
        joy_advancedinit = false;
    }

    if (name != NULL)
    {
        Com_Printf("\nSDL3 gamepad detected: %s%s\n\n", name,
                   SDL_IsGamepad(instance_id) ? "" : " (no mapping, raw joystick)");
        if (joy_name != NULL && strcmp(joy_name->string, "joystick") == 0)
            Cvar_Set("joy_name", name);
    }

    return true;
}

// every device SDL knows of (a gamepad is a joystick too); true when one is open
static bool IN_OpenFirstGamepad(void)
{
    SDL_JoystickID *ids;
    int count;
    int i;

    ids = SDL_GetJoysticks(&count);
    if (ids != NULL)
    {
        for (i = 0; i < count; i++)
            IN_OpenGamepadByID(ids[i]);
        SDL_free(ids);
    }
    return IN_GamepadDeviceCount() > 0;
}

// a raw joystick's axis for a gamepad axis: the sticks only
static int IN_RawJoystickAxis(SDL_GamepadAxis axis)
{
    switch (axis)
    {
    case SDL_GAMEPAD_AXIS_LEFTX:  return 0;
    case SDL_GAMEPAD_AXIS_LEFTY:  return 1;
    case SDL_GAMEPAD_AXIS_RIGHTX: return 2;
    case SDL_GAMEPAD_AXIS_RIGHTY: return 3;
    default:                      return -1;
    }
}

// the axis of the device pushed the furthest that way, -32768..32767
static Sint16 IN_GamepadAxisRaw(SDL_GamepadAxis axis)
{
    Sint16 result = 0;
    int i;

    for (i = 0; i < joy_gamepad_count; i++)
    {
        const Sint16 value = SDL_GetGamepadAxis(joy_gamepads[i], axis);
        if (abs((int)value) > abs((int)result))
            result = value;
    }

    const int rawAxis = IN_RawJoystickAxis(axis);
    for (i = 0; rawAxis >= 0 && i < joy_raw_count; i++)
    {
        if (rawAxis >= SDL_GetNumJoystickAxes(joy_raw[i]))
            continue;
        const Sint16 value = SDL_GetJoystickAxis(joy_raw[i], rawAxis);
        if (abs((int)value) > abs((int)result))
            result = value;
    }
    return result;
}

static bool IN_RawJoystickButtonDown(SDL_Joystick *joystick, SDL_GamepadButton button)
{
    Uint8 hatMask = 0;
    int index;

    switch (button)
    {
    case SDL_GAMEPAD_BUTTON_DPAD_UP:    hatMask = SDL_HAT_UP; break;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: hatMask = SDL_HAT_RIGHT; break;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:  hatMask = SDL_HAT_DOWN; break;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:  hatMask = SDL_HAT_LEFT; break;
    default: break;
    }
    if (hatMask)
        return SDL_GetNumJoystickHats(joystick) > 0 && (SDL_GetJoystickHat(joystick, 0) & hatMask) != 0;

    // the hardware button with the index of this button in joy_buttons
    for (index = 0; index < JOY_MAPPED_BUTTONS; index++)
    {
        if (joy_buttons[index] == button)
            break;
    }
    return index < JOY_MAPPED_BUTTONS && index < SDL_GetNumJoystickButtons(joystick) &&
           SDL_GetJoystickButton(joystick, index);
}

static bool IN_GamepadButtonDown(SDL_GamepadButton button)
{
    int i;

    for (i = 0; i < joy_gamepad_count; i++)
    {
        if (SDL_GetGamepadButton(joy_gamepads[i], button))
            return true;
    }
    for (i = 0; i < joy_raw_count; i++)
    {
        if (IN_RawJoystickButtonDown(joy_raw[i], button))
            return true;
    }
    return false;
}

static void IN_UpdateGamepadAxes(void)
{
    if (!IN_GamepadDeviceCount())
        return;

    joy_raw_values[JOY_AXIS_X] = (uint32_t)((int)IN_GamepadAxisRaw(SDL_GAMEPAD_AXIS_LEFTX) + 32768);
    joy_raw_values[JOY_AXIS_Y] = (uint32_t)((int)IN_GamepadAxisRaw(SDL_GAMEPAD_AXIS_LEFTY) + 32768);
    joy_raw_values[JOY_AXIS_R] = (uint32_t)((int)IN_GamepadAxisRaw(SDL_GAMEPAD_AXIS_RIGHTX) + 32768);
    joy_raw_values[JOY_AXIS_U] = (uint32_t)((int)IN_GamepadAxisRaw(SDL_GAMEPAD_AXIS_RIGHTY) + 32768);

    /* SDL3 exposes triggers as 0..32767 rather than centered axes. Keep them
     * neutral in the legacy six-axis map so advanced configurations do not
     * accidentally interpret an unpressed trigger as full negative travel. */
    joy_raw_values[JOY_AXIS_Z] = 32768;
    joy_raw_values[JOY_AXIS_V] = 32768;
}

// one open device closed (unplugged, or no longer allowed)
static void IN_CloseGamepadDevice(SDL_JoystickID instance_id)
{
    int i;

    for (i = 0; i < joy_gamepad_count; i++)
    {
        if (SDL_GetGamepadID(joy_gamepads[i]) != instance_id)
            continue;
        SDL_CloseGamepad(joy_gamepads[i]);
        joy_gamepads[i] = joy_gamepads[--joy_gamepad_count];
        joy_gamepads[joy_gamepad_count] = NULL;
        break;
    }
    for (i = 0; i < joy_raw_count; i++)
    {
        if (SDL_GetJoystickID(joy_raw[i]) != instance_id)
            continue;
        SDL_CloseJoystick(joy_raw[i]);
        joy_raw[i] = joy_raw[--joy_raw_count];
        joy_raw[joy_raw_count] = NULL;
        break;
    }
    // keys held through the device that went away come up; the others press again on the next poll
    if (IN_GamepadDeviceCount() == 0)
        IN_CloseGamepad();
    else
        IN_ReleaseGamepadKeys();
}

/* A device unplugged (or the on-screen sticks' virtual pad detached): closed, and the devices attached all along
 * that were not open (no room for them, or added while the limit was reached) are taken: nothing raises an ADDED
 * event for a device that was already there. */
static void IN_HandleGamepadRemoved(SDL_JoystickID instance_id)
{
    if (!IN_GamepadDeviceOpen(instance_id))
        return;
    IN_CloseGamepadDevice(instance_id);
    if (IN_GamepadsEnabled())
        IN_OpenFirstGamepad();
}

#ifdef __ANDROID__
// the open devices the on-screen controls' state no longer allows: the real pads once the on-screen controls are on
static void IN_CloseDisallowedGamepads(void)
{
    int i;

    for (i = joy_gamepad_count - 1; i >= 0; i--)
    {
        const SDL_JoystickID id = SDL_GetGamepadID(joy_gamepads[i]);
        if (!IN_GamepadAllowed(id))
            IN_CloseGamepadDevice(id);
    }
    for (i = joy_raw_count - 1; i >= 0; i--)
    {
        const SDL_JoystickID id = SDL_GetJoystickID(joy_raw[i]);
        if (!IN_GamepadAllowed(id))
            IN_CloseGamepadDevice(id);
    }
}
#endif

/* The open devices made to match what is allowed when that changes: gamepads turned on or off (in_joystick on the
 * desktop), the on-screen controls shown or hidden (Android; the launcher says it before the game starts, this
 * holds whatever the order). Connections and disconnections themselves come as SDL events (IN_PumpEventsInternal):
 * nothing is polled. */
static void IN_SyncGamepads(void)
{
    const int enabled = IN_GamepadsEnabled() ? 1 : 0;
#ifdef __ANDROID__
    const int onscreen = DK_Android_OnScreenControlsEnabled() ? 1 : 0;

    if (enabled == joy_sync_enabled && onscreen == joy_sync_onscreen)
        return;
    joy_sync_onscreen = onscreen;
#else
    if (enabled == joy_sync_enabled)
        return;
#endif
    joy_sync_enabled = enabled;

    if (!enabled)
    {
        IN_CloseGamepad();
        return;
    }
#ifdef __ANDROID__
    IN_CloseDisallowedGamepads();
#endif
    IN_OpenFirstGamepad();
}

/* The menus' cursor where the mouse is, in the order of the events: the buttons act on the position DKM has
   (DKM_MouseDown captures the button under it, DKM_MouseUp presses it if still over it). It was only read once a
   frame, after the events (IN_MouseMoveMenu, from the frame's usercmd): a tap's motion and press come in one batch,
   so a tap pressed where the previous one had been and released over the new button - the first tap on a button
   only moved the cursor there. */
static void IN_MenuCursorAt(float x, float y)
{
    if (cls.key_dest == key_menu)
        DKM_MousePos((int)x, (int)y);
}

static void IN_PumpEventsInternal(void)
{
    SDL_Event event;

    while (SDL_PollEvent(&event))
    {
        switch (event.type)
        {
        case SDL_EVENT_QUIT:
            Com_Quit();
            break;

        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP:
            IN_KeyEvent(&event.key);
            break;

        case SDL_EVENT_MOUSE_MOTION:
            if (!SDL_GetWindowRelativeMouseMode(g_sdl_window))
                IN_MenuCursorAt(event.motion.x, event.motion.y);
            break;

        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        {
            int index;
            int mask;
            if (!SDL_GetWindowRelativeMouseMode(g_sdl_window))
                IN_MenuCursorAt(event.button.x, event.button.y);
            switch (event.button.button)
            {
            case SDL_BUTTON_LEFT:   index = 0; break;
            case SDL_BUTTON_RIGHT:  index = 1; break;
            case SDL_BUTTON_MIDDLE: index = 2; break;
            default: index = -1; break;
            }
            if (index >= 0)
            {
                mask = 1 << index;
                if (!(mouse_oldbuttonstate & mask))
                    Key_Event(K_MOUSE1 + index, true, IN_EventTime());
                mouse_oldbuttonstate |= mask;
            }
            break;
        }

        case SDL_EVENT_MOUSE_BUTTON_UP:
        {
            int index;
            int mask;
            if (!SDL_GetWindowRelativeMouseMode(g_sdl_window))
                IN_MenuCursorAt(event.button.x, event.button.y);
            switch (event.button.button)
            {
            case SDL_BUTTON_LEFT:   index = 0; break;
            case SDL_BUTTON_RIGHT:  index = 1; break;
            case SDL_BUTTON_MIDDLE: index = 2; break;
            default: index = -1; break;
            }
            if (index >= 0)
            {
                mask = 1 << index;
                if (mouse_oldbuttonstate & mask)
                    Key_Event(K_MOUSE1 + index, false, IN_EventTime());
                mouse_oldbuttonstate &= ~mask;
            }
            break;
        }

        case SDL_EVENT_MOUSE_WHEEL:
            if (event.wheel.y > 0.0f)
            {
                Key_Event(K_MWHEELUP, true, IN_EventTime());
                Key_Event(K_MWHEELUP, false, IN_EventTime());
            }
            else if (event.wheel.y < 0.0f)
            {
                Key_Event(K_MWHEELDOWN, true, IN_EventTime());
                Key_Event(K_MWHEELDOWN, false, IN_EventTime());
            }
            break;

#ifndef __ANDROID__
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            IN_Activate(false);
            AppActivate(false, false);
            break;

        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            IN_Activate(true);
            AppActivate(true, false);
            break;
#else
        /* Android: the activity going to the background and coming back (the window keeps its focus under the
           launcher's keyboard and dialogs). The game thread is held by SDL while the app is in the background;
           the sound is paused by the audio engine's own event watch (android/dk_mixer.cpp). */
        case SDL_EVENT_WILL_ENTER_BACKGROUND:
            IN_ReleaseGamepadKeys();
            IN_Activate(false);
            AppActivate(false, true);
            break;

        case SDL_EVENT_DID_ENTER_FOREGROUND:
            IN_Activate(true);
            AppActivate(true, false);
            break;
#endif

        /* Hotplug: a pad connected, or the on-screen sticks' virtual pad attached when a stick is first touched.
           With the on-screen controls on only a virtual pad is taken (IN_OpenGamepadByID). */
        case SDL_EVENT_GAMEPAD_ADDED:
            if (IN_GamepadsEnabled())
                IN_OpenGamepadByID(event.gdevice.which);
            break;

        case SDL_EVENT_JOYSTICK_ADDED:
            // a device with a mapping also raises SDL_EVENT_GAMEPAD_ADDED: taken here only without one
            if (IN_GamepadsEnabled() && !SDL_IsGamepad(event.jdevice.which))
                IN_OpenGamepadByID(event.jdevice.which);
            break;

        case SDL_EVENT_GAMEPAD_REMOVED:
            IN_HandleGamepadRemoved(event.gdevice.which);
            break;

        case SDL_EVENT_JOYSTICK_REMOVED:
            IN_HandleGamepadRemoved(event.jdevice.which);
            break;

        default:
            break;
        }
    }
}

void IN_PumpEvents(void)
{
    if (!g_sdl_initialized)
        return;
    IN_PumpEventsInternal();
}

void IN_SetSDLWindow(SDL_Window *window)
{
    g_sdl_window = window;
}

void IN_ActivateMouse(void)
{
    if (!mouseinitialized || g_sdl_window == NULL || !in_mouse->value)
    {
        mouseactive = false;
        return;
    }

    /* Always reassert the gameplay mouse state.  SDL/window managers can
       restore a visible cursor or drop the grab during a menu transition,
       even though our local mouseactive flag is still set. */
    if (!SDL_GetWindowMouseGrab(g_sdl_window))
    {
        if (!SDL_SetWindowMouseGrab(g_sdl_window, true))
            Com_Printf("SDL3: failed to grab mouse window: %s\n", SDL_GetError());
    }

    if (!SDL_GetWindowRelativeMouseMode(g_sdl_window))
    {
        if (!SDL_SetWindowRelativeMouseMode(g_sdl_window, true))
        {
            Com_Printf("SDL3: failed to enable relative mouse mode: %s\n", SDL_GetError());
            mouseactive = false;
            return;
        }

        SDL_WarpMouseInWindow(g_sdl_window, (float)viddef.width * 0.5f,
                              (float)viddef.height * 0.5f);

        old_mouse_x = old_mouse_y = 0;
        mouse_x = mouse_y = 0;
        mx_accum = my_accum = 0;
    }

    SDL_HideCursor();
    mouseactive = true;
}

qboolean IN_HandleSetCursor(void)
{
    if (g_sdl_window == NULL)
        return false;

    if (!mouseactive)
        return false;

    SDL_HideCursor();
    return true;
}

void IN_DeactivateMouse(void)
{
    if (!mouseinitialized)
        return;

    if (g_sdl_window != NULL)
    {
        SDL_SetWindowRelativeMouseMode(g_sdl_window, false);
        SDL_SetWindowMouseGrab(g_sdl_window, false);
    }

    mouseactive = false;

    /* In an active fullscreen game/menu state the OS cursor must remain
       hidden.  Show it only when the application has actually lost focus or
       when running windowed. */
    if (vid_fullscreen != NULL && vid_fullscreen->value != 0.0f && in_appactive)
        SDL_HideCursor();
    else
        SDL_ShowCursor();
}

static void IN_StartupMouse(void)
{
    cvar_t *cv;

    cv = Cvar_Get("in_initmouse", "1", CVAR_NOSET);
    if (!cv->value)
        return;

    mouseinitialized = true;
    mouse_buttons = 3;
}

/* The menus' cursor follows the mouse when the mouse moves. It was put under the mouse every frame: the arrows,
 * the d-pad, the left stick (CMenuMain::NavKey) and the right stick (IN_GamepadMenuCursor) moved it and the next
 * frame took it back - nothing seemed to move.
 * When they move it, SDL's mouse goes there: a mouse button that SDL presses where its mouse is (the launcher's
 * on-screen fire button in the menus, SDL_SendVirtualMouseButton) clicks where the cursor is, not where the last
 * touch was (each button event puts the cursor where it happened, IN_MenuCursorAt). */
static void IN_MouseMoveMenu(void)
{
    static float last_x = -1.0f;
    static float last_y = -1.0f;
    float x;
    float y;

    if (g_sdl_window == NULL)
        return;

    SDL_GetMouseState(&x, &y);
    if (x != last_x || y != last_y)
    {
        last_x = x;
        last_y = y;
        DKM_MousePos((int)x, (int)y);
        return;
    }

    int cursor_x;
    int cursor_y;
    DKM_GetMousePos(&cursor_x, &cursor_y);
    if ((int)x != cursor_x || (int)y != cursor_y)
    {
        SDL_WarpMouseInWindow(g_sdl_window, (float)cursor_x, (float)cursor_y);
        SDL_GetMouseState(&last_x, &last_y);
    }
}

static void IN_MouseMove(usercmd_t *cmd)
{
    float fmx;
    float fmy;
    int mx;
    int my;
    static int zerocount;

    if (cls.key_dest == key_menu)
    {
        IN_MouseMoveMenu();
        return;
    }

    if (!mouseactive)
        return;

    fmx = 0.0f;
    fmy = 0.0f;
    if (g_sdl_window != NULL)
        SDL_GetRelativeMouseState(&fmx, &fmy);

    {
        /* SDL3 reports fractional motion: what does not make a whole step yet is carried to the next frame
           instead of dropped (slow touch, gyro and high resolution mice move less than a step per frame) */
        static float carry_x;
        static float carry_y;
        fmx += carry_x;
        fmy += carry_y;
        mx = (int)fmx;
        my = (int)fmy;
        carry_x = fmx - (float)mx;
        carry_y = fmy - (float)my;
    }

    if (CIN_GCE_MouseMove(mx, my) == 1)
        return;

    DKM_MouseMove(mx, my);

    if ((mx == 0) && (my == 0))
    {
        zerocount++;
        if (zerocount == 1)
        {
            mx = old_mouse_x;
            my = old_mouse_y;
        }
    }
    else
    {
        zerocount = 0;
    }

    if (!mx && !my)
        return;

    if (m_filter->value)
    {
        mouse_x = (mx + old_mouse_x) / 2;
        mouse_y = (my + old_mouse_y) / 2;
    }
    else
    {
        mouse_x = mx;
        mouse_y = my;
    }

    old_mouse_x = mx;
    old_mouse_y = my;

    mouse_x = (int)(mouse_x * sensitivity->value);
    mouse_y = (int)(mouse_y * sensitivity->value);

    if ((in_strafe.state & 1) || (lookstrafe->value && mlooking))
        cmd->sidemove += m_side->value * mouse_x;
    else
        cl.viewangles.y -= m_yaw->value * mouse_x;

    if ((mlooking || freelook->value) && !(in_strafe.state & 1))
        cl.viewangles.x += m_pitch->value * mouse_y;
    else
        cmd->forwardmove -= m_forward->value * mouse_y;
}

static uint32_t *RawValuePointer(int axis)
{
    if (axis < 0 || axis >= JOY_MAX_AXES)
        return &joy_raw_values[JOY_AXIS_Z];
    return &joy_raw_values[axis];
}

static void Joy_AdvancedUpdate_f(void)
{
    int i;
    uint32_t dwTemp;

    for (i = 0; i < JOY_MAX_AXES; i++)
    {
        dwAxisMap[i] = AxisNada;
        dwControlMap[i] = JOY_ABSOLUTE_AXIS;
        pdwRawValue[i] = RawValuePointer(i);
    }

    if (joy_advanced->value == 0.0)
    {
        dwAxisMap[JOY_AXIS_X] = AxisTurn;
        dwAxisMap[JOY_AXIS_Y] = AxisForward;
    }
    else
    {
        if (strcmp(joy_name->string, "joystick") != 0)
            Com_Printf("\n%s configured\n\n", joy_name->string);

        dwTemp = (uint32_t)joy_advaxisx->value;
        dwAxisMap[JOY_AXIS_X] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_X] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisy->value;
        dwAxisMap[JOY_AXIS_Y] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_Y] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisz->value;
        dwAxisMap[JOY_AXIS_Z] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_Z] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisr->value;
        dwAxisMap[JOY_AXIS_R] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_R] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisu->value;
        dwAxisMap[JOY_AXIS_U] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_U] = dwTemp & JOY_RELATIVE_AXIS;

        dwTemp = (uint32_t)joy_advaxisv->value;
        dwAxisMap[JOY_AXIS_V] = dwTemp & 0x0000000fU;
        dwControlMap[JOY_AXIS_V] = dwTemp & JOY_RELATIVE_AXIS;
    }
}

void IN_StartupJoystick(void)
{
    cvar_t *cv;

    joy_avail = false;

    // what the startup matched: IN_SyncGamepads acts from the next change on
    joy_sync_enabled = IN_GamepadsEnabled() ? 1 : 0;
#ifdef __ANDROID__
    joy_sync_onscreen = DK_Android_OnScreenControlsEnabled() ? 1 : 0;
#endif

    cv = Cvar_Get("in_initjoy", "1", CVAR_NOSET);
    if (!cv->value || !joy_sync_enabled)
        return;

    IN_OpenFirstGamepad();
}

static float IN_GamepadAxis(SDL_GamepadAxis axis)
{
    const float value = (float)IN_GamepadAxisRaw(axis) / 32767.0f;
    return value < -1.0f ? -1.0f : (value > 1.0f ? 1.0f : value);
}

static bool IN_GamepadSlotDown(int slot)
{
    if (slot < JOY_MAPPED_BUTTONS)
        return IN_GamepadButtonDown(joy_buttons[slot]);

    switch (slot)
    {
    case JOY_SLOT_DPAD_UP:       return IN_GamepadButtonDown(SDL_GAMEPAD_BUTTON_DPAD_UP);
    case JOY_SLOT_DPAD_RIGHT:    return IN_GamepadButtonDown(SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
    case JOY_SLOT_DPAD_DOWN:     return IN_GamepadButtonDown(SDL_GAMEPAD_BUTTON_DPAD_DOWN);
    case JOY_SLOT_DPAD_LEFT:     return IN_GamepadButtonDown(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
    case JOY_SLOT_LEFT_TRIGGER:  return IN_GamepadAxisRaw(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > JOY_TRIGGER_PRESS;
    case JOY_SLOT_RIGHT_TRIGGER: return IN_GamepadAxisRaw(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > JOY_TRIGGER_PRESS;
    default:
        break;
    }

    // the left stick steps through the menus only
    if (!IN_GamepadDrivesMenu())
        return false;
    switch (slot)
    {
    case JOY_SLOT_STICK_UP:    return IN_GamepadAxis(SDL_GAMEPAD_AXIS_LEFTY) < -JOY_STICK_MENU;
    case JOY_SLOT_STICK_RIGHT: return IN_GamepadAxis(SDL_GAMEPAD_AXIS_LEFTX) > JOY_STICK_MENU;
    case JOY_SLOT_STICK_DOWN:  return IN_GamepadAxis(SDL_GAMEPAD_AXIS_LEFTY) > JOY_STICK_MENU;
    case JOY_SLOT_STICK_LEFT:  return IN_GamepadAxis(SDL_GAMEPAD_AXIS_LEFTX) < -JOY_STICK_MENU;
    default:                   return false;
    }
}

void IN_Commands(void)
{
    const unsigned now = IN_EventTime();
    int slot;

    // the configs are read by now: the default commands of the gamepad's (and on Android the on-screen
    // buttons') keys
    if (!joy_default_binds_applied)
    {
        joy_default_binds_applied = true;
#ifdef __ANDROID__
        IN_ApplyAndroidDefaults();
#else
        IN_ApplyDefaultGamepadBinds(false);
#endif
    }

    IN_SyncGamepads();

    if (!joy_avail || IN_GamepadDeviceCount() == 0 || !IN_GamepadsEnabled())
        return;

    const bool menu = IN_GamepadDrivesMenu();
    for (slot = 0; slot < JOY_SLOTS; slot++)
    {
        const bool down = IN_GamepadSlotDown(slot);

        if (down && !joy_sent_key[slot])
        {
            const int key = menu ? IN_GamepadMenuKey(slot) : IN_GamepadGameKey(slot);
            if (key)
            {
                Key_Event(key, true, now);
                joy_sent_key[slot] = key;
                joy_press_time[slot] = now;
                joy_repeat_time[slot] = now;
            }
        }
        else if (!down && joy_sent_key[slot])
        {
            Key_Event(joy_sent_key[slot], false, now);
            joy_sent_key[slot] = 0;
        }
        else if (down && menu && IN_GamepadSlotRepeats(joy_sent_key[slot]) &&
                 now - joy_press_time[slot] >= JOY_REPEAT_DELAY &&
                 now - joy_repeat_time[slot] >= JOY_REPEAT_INTERVAL)
        {
            // a held arrow repeats like a held keyboard key
            Key_Event(joy_sent_key[slot], true, now);
            joy_repeat_time[slot] = now;
        }
    }

    IN_GamepadMenuCursor(now);
}

// a stick axis past the dead zone, rescaled to 0..1 from there
static float IN_GamepadStick(SDL_GamepadAxis axis)
{
    const float deadzone = (joy_deadzone != NULL) ? SDL_clamp(joy_deadzone->value, 0.0f, 0.9f) : 0.15f;
    const float value = IN_GamepadAxis(axis);
    const float magnitude = fabsf(value);

    if (magnitude <= deadzone)
        return 0.0f;
    const float scaled = (magnitude - deadzone) / (1.0f - deadzone);
    return value < 0.0f ? -scaled : scaled;
}

/* The right stick moves the DKM menus' cursor like a mouse (the left stick and the d-pad step from control to
 * control, A clicks where the cursor is: CMenuMain::NavKey). Squared, so it is fine near the middle; at full tilt
 * about 1.2 window heights a second. */
#define JOY_MENU_CURSOR_SPEED 1.2f

static void IN_GamepadMenuCursor(unsigned now)
{
    static unsigned last_time;
    static float carry_x;
    static float carry_y;
    const unsigned elapsed = last_time ? now - last_time : 0;

    last_time = now;
    if (cls.key_dest != key_menu || !DKM_InMenu() || elapsed == 0 || elapsed > 100)
    {
        // not in a menu, its first frame, or after a pause: no jump from the time away
        carry_x = carry_y = 0.0f;
        return;
    }

    float x = IN_GamepadStick(SDL_GAMEPAD_AXIS_RIGHTX);
    float y = IN_GamepadStick(SDL_GAMEPAD_AXIS_RIGHTY);
    if (x == 0.0f && y == 0.0f)
    {
        carry_x = carry_y = 0.0f;
        return;
    }
    x *= fabsf(x);
    y *= fabsf(y);

    const float pixels = JOY_MENU_CURSOR_SPEED * (float)viddef.height * (float)elapsed / 1000.0f;
    const float fx = x * pixels + carry_x;
    const float fy = y * pixels + carry_y;
    const int mx = (int)fx;
    const int my = (int)fy;
    carry_x = fx - (float)mx;
    carry_y = fy - (float)my;
    if (mx != 0 || my != 0)
        DKM_MouseMove(mx, my);
}

// left stick: move and strafe; right stick: turn and look up/down, finer near the middle
static void IN_JoyMoveTwinStick(usercmd_t *cmd)
{
    float speed;
    const float aspeed = cls.frametime;
    const float moveScale = (joy_move_sensitivity != NULL) ? joy_move_sensitivity->value : 1.0f;
    const float lookScale = (joy_look_sensitivity != NULL) ? joy_look_sensitivity->value : 1.0f;

    if ((in_speed.state & 1) ^ (int)cl_run->value)
        speed = 2.0f;
    else
        speed = 1.0f;

    const float side = IN_GamepadStick(SDL_GAMEPAD_AXIS_LEFTX);
    const float forward = -IN_GamepadStick(SDL_GAMEPAD_AXIS_LEFTY);
    cmd->sidemove += side * moveScale * speed * cl_sidespeed->value;
    cmd->forwardmove += forward * moveScale * speed * cl_forwardspeed->value;

    float yaw = IN_GamepadStick(SDL_GAMEPAD_AXIS_RIGHTX);
    float pitch = IN_GamepadStick(SDL_GAMEPAD_AXIS_RIGHTY);
    yaw *= fabsf(yaw);
    pitch *= fabsf(pitch);
    if (joy_invert_y != NULL && joy_invert_y->value)
        pitch = -pitch;

    cl.viewangles.y -= yaw * lookScale * aspeed * cl_yawspeed->value;
    cl.viewangles.x += pitch * lookScale * aspeed * cl_pitchspeed->value;
}

static void IN_JoyMove(usercmd_t *cmd)
{
    float speed;
    float aspeed;
    float fAxisValue;
    int i;

    if (joy_advancedinit != true)
    {
        Joy_AdvancedUpdate_f();
        joy_advancedinit = true;
    }

    if (!joy_avail || IN_GamepadDeviceCount() == 0 || !IN_GamepadsEnabled())
        return;

    // the cinematic/menu states read the gamepad as keys (IN_Commands)
    if (IN_GamepadDrivesMenu())
        return;

    if (joy_advanced->value == 0.0 && joy_twinstick != NULL && joy_twinstick->value)
    {
        IN_JoyMoveTwinStick(cmd);
        return;
    }

    IN_UpdateGamepadAxes();

    if ((in_speed.state & 1) ^ (int)cl_run->value)
        speed = 2.0f;
    else
        speed = 1.0f;

    aspeed = speed * cls.frametime;

    for (i = 0; i < JOY_MAX_AXES; i++)
    {
        fAxisValue = (float)*pdwRawValue[i];
        fAxisValue -= 32768.0f;
        fAxisValue /= 32768.0f;

        switch (dwAxisMap[i])
        {
        case AxisForward:
            if ((joy_advanced->value == 0.0) && mlooking)
            {
                if (fabs(fAxisValue) > joy_pitchthreshold->value)
                {
                    if (m_pitch->value < 0.0)
                        cl.viewangles.x -= (fAxisValue * joy_pitchsensitivity->value) * aspeed * cl_pitchspeed->value;
                    else
                        cl.viewangles.x += (fAxisValue * joy_pitchsensitivity->value) * aspeed * cl_pitchspeed->value;
                }
            }
            else if (fabs(fAxisValue) > joy_forwardthreshold->value)
            {
                cmd->forwardmove += (fAxisValue * joy_forwardsensitivity->value) * speed * cl_forwardspeed->value;
            }
            break;

        case AxisSide:
            if (fabs(fAxisValue) > joy_sidethreshold->value)
                cmd->sidemove += (fAxisValue * joy_sidesensitivity->value) * speed * cl_sidespeed->value;
            break;

        case AxisUp:
            if (fabs(fAxisValue) > joy_upthreshold->value)
                cmd->upmove += (fAxisValue * joy_upsensitivity->value) * speed * cl_upspeed->value;
            break;

        case AxisTurn:
            if ((in_strafe.state & 1) || (lookstrafe->value && mlooking))
            {
                if (fabs(fAxisValue) > joy_sidethreshold->value)
                    cmd->sidemove -= (fAxisValue * joy_sidesensitivity->value) * speed * cl_sidespeed->value;
            }
            else if (fabs(fAxisValue) > joy_yawthreshold->value)
            {
                if (dwControlMap[i] == JOY_ABSOLUTE_AXIS)
                    cl.viewangles.y += (fAxisValue * joy_yawsensitivity->value) * aspeed * cl_yawspeed->value;
                else
                    cl.viewangles.y += (fAxisValue * joy_yawsensitivity->value) * speed * 180.0f;
            }
            break;

        case AxisLook:
            if (mlooking && fabs(fAxisValue) > joy_pitchthreshold->value)
            {
                if (dwControlMap[i] == JOY_ABSOLUTE_AXIS)
                    cl.viewangles.x += (fAxisValue * joy_pitchsensitivity->value) * aspeed * cl_pitchspeed->value;
                else
                    cl.viewangles.x += (fAxisValue * joy_pitchsensitivity->value) * speed * 180.0f;
            }
            break;

        default:
            break;
        }
    }
}

void IN_Init(void)
{
    m_filter = Cvar_Get("m_filter", "0", CVAR_ARCHIVE);
    in_mouse = Cvar_Get("in_mouse", "1", CVAR_ARCHIVE);

#ifdef __ANDROID__
    /* The game starts in the foreground: SCR_UpdateScreen draws nothing until in_appactive, which on Android only the
       lifecycle events set (no focus events here) - and SDL sends them on a change only: a pause and a resume queued
       together (the Bluetooth permission dialog at the gamepads' start) cancel out in its lifecycle queue. It never
       went active: not one frame was presented, a black screen. */
    IN_Activate(true);

    // a gamepad works as soon as it is connected
    in_joystick = Cvar_Get("in_joystick", "1", CVAR_ARCHIVE);
    joy_twinstick = Cvar_Get("joy_twinstick", "1", CVAR_ARCHIVE);
#else
    in_joystick = Cvar_Get("in_joystick", "0", CVAR_ARCHIVE);
    joy_twinstick = Cvar_Get("joy_twinstick", "0", CVAR_ARCHIVE);
#endif
    joy_deadzone = Cvar_Get("joy_deadzone", "0.15", CVAR_ARCHIVE);
    joy_look_sensitivity = Cvar_Get("joy_look_sensitivity", "1.5", CVAR_ARCHIVE);
    joy_move_sensitivity = Cvar_Get("joy_move_sensitivity", "1", CVAR_ARCHIVE);
    joy_invert_y = Cvar_Get("joy_invert_y", "0", CVAR_ARCHIVE);
    joy_name = Cvar_Get("joy_name", "joystick", 0);
    joy_advanced = Cvar_Get("joy_advanced", "0", 0);
    joy_advaxisx = Cvar_Get("joy_advaxisx", "0", 0);
    joy_advaxisy = Cvar_Get("joy_advaxisy", "0", 0);
    joy_advaxisz = Cvar_Get("joy_advaxisz", "0", 0);
    joy_advaxisr = Cvar_Get("joy_advaxisr", "0", 0);
    joy_advaxisu = Cvar_Get("joy_advaxisu", "0", 0);
    joy_advaxisv = Cvar_Get("joy_advaxisv", "0", 0);
    joy_forwardthreshold = Cvar_Get("joy_forwardthreshold", "0.15", 0);
    joy_sidethreshold = Cvar_Get("joy_sidethreshold", "0.15", 0);
    joy_upthreshold = Cvar_Get("joy_upthreshold", "0.15", 0);
    joy_pitchthreshold = Cvar_Get("joy_pitchthreshold", "0.15", 0);
    joy_yawthreshold = Cvar_Get("joy_yawthreshold", "0.15", 0);
    joy_forwardsensitivity = Cvar_Get("joy_forwardsensitivity", "-1", 0);
    joy_sidesensitivity = Cvar_Get("joy_sidesensitivity", "-1", 0);
    joy_upsensitivity = Cvar_Get("joy_upsensitivity", "-1", 0);
    joy_pitchsensitivity = Cvar_Get("joy_pitchsensitivity", "1", 0);
    joy_yawsensitivity = Cvar_Get("joy_yawsensitivity", "-1", 0);

    v_centermove = Cvar_Get("v_centermove", "0.15", 0);
    v_centerspeed = Cvar_Get("v_centerspeed", "500", 0);

    Cmd_AddCommand("+mlook", IN_MLookDown);
    Cmd_AddCommand("-mlook", IN_MLookUp);
    Cmd_AddCommand("joy_advancedupdate", Joy_AdvancedUpdate_f);

    /* Hints have to be set before the gamepad subsystem starts: the HIDAPI drivers SDL leaves off by default
       (a PS3 pad is named but moves nothing without its driver), and no TV remote taken for a joystick. */
    SDL_SetHint(SDL_HINT_TV_REMOTE_AS_JOYSTICK, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_GAMEINPUT, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS3, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS4, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAMDECK, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_STEAM, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_WII, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_SWITCH, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_JOY_CONS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_COMBINE_JOY_CONS, "1");
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_GAMECUBE, "1");

    if (!SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        Com_Printf("SDL3 input init failed: %s\n", SDL_GetError());
        mouseinitialized = false;
        return;
    }

#ifdef __ANDROID__
    // the launcher's gamecontrollerdb.txt: mappings for pads Android reports without a layout SDL knows
    {
        const char *controllerDB = DK_Android_GetControllerDBPath();
        const int added = (controllerDB && controllerDB[0]) ? SDL_AddGamepadMappingsFromFile(controllerDB) : -1;
        if (added < 0)
            Com_Printf("SDL3 input: couldn't load the gamepad mappings %s: %s\n",
                       controllerDB ? controllerDB : "", SDL_GetError());
        else
            Com_Printf("SDL3 input: %d gamepad mappings from %s\n", added, controllerDB);
    }
#endif

    /* FPS input must never leave a hardware/Windows cursor visible while
       relative mouse mode is active. */
    SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_CURSOR_VISIBLE, "0");

    g_sdl_initialized = true;

    if (g_sdl_window == NULL)
        Com_Printf("SDL3 input: no SDL window is available yet\n");

    IN_StartupMouse();
    IN_StartupJoystick();
}

void IN_Shutdown(void)
{
    IN_CloseGamepad();
    joy_sync_enabled = -1;
#ifdef __ANDROID__
    joy_sync_onscreen = -1;
#endif
    IN_DeactivateMouse();

    g_sdl_window = NULL;
    g_sdl_initialized = false;
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void IN_Activate(qboolean active)
{
    if (active)
    {
        in_appactive = true;
        mouseactive = false;
    }
    else
    {
        IN_DeactivateMouse();
        in_appactive = false;
    }
}

void IN_Frame(void)
{
    if (!mouseinitialized)
        return;

    if (in_mouse == NULL || in_appactive == false)
    {
        IN_DeactivateMouse();
        return;
    }

    if (Cvar_VariableValue("paused"))
    {
        IN_DeactivateMouse();
        SDL_HideCursor();
        return;
    }

    if (!cl.refresh_prepped ||
        cls.key_dest == key_console ||
        cls.key_dest == key_menu)
    {
#ifndef __ANDROID__
        if (Cvar_VariableValue("vid_fullscreen") == 0)
#endif
        {
            /* Android (always "fullscreen", the PC config says vid_fullscreen 1): the relative mode in a level only,
               as Doom 64's. In it SDL does not put the cursor where the finger is - a menu tap would not be a click
               at the finger (the launcher sends taps as absolute touches there) */
            IN_DeactivateMouse();
            return;
        }
    }

    IN_ActivateMouse();

    /* Fullscreen gameplay is an exclusive mouse state: keep the SDL window
       grabbed and the cursor hidden even if the OS/window manager touched
       the pointer during the preceding menu transition. */
    if (vid_fullscreen != NULL && vid_fullscreen->value != 0.0f &&
        cls.key_dest == key_game && g_sdl_window != NULL)
    {
        if (!SDL_GetWindowMouseGrab(g_sdl_window))
            SDL_SetWindowMouseGrab(g_sdl_window, true);
        if (!SDL_GetWindowRelativeMouseMode(g_sdl_window))
            SDL_SetWindowRelativeMouseMode(g_sdl_window, true);
        SDL_HideCursor();
    }
}

void IN_Move(usercmd_t *cmd)
{
    IN_MouseMove(cmd);
    if (in_appactive)
        IN_JoyMove(cmd);
}

void IN_ClearStates(void)
{
    mx_accum = 0;
    my_accum = 0;
    mouse_oldbuttonstate = 0;
}

void IN_MenuMouseSetup(void)
{
    if (g_sdl_window == NULL)
        return;

    IN_DeactivateMouse();
    SDL_SetWindowRelativeMouseMode(g_sdl_window, false);
    SDL_GetRelativeMouseState(NULL, NULL);
    SDL_SetWindowMouseGrab(g_sdl_window, true);
    SDL_WarpMouseInWindow(g_sdl_window, (float)viddef.width * 0.5f,
                          (float)viddef.height * 0.5f);
    old_mouse_x = old_mouse_y = 0;
    mouse_x = mouse_y = 0;
    mx_accum = my_accum = 0;
    SDL_HideCursor();
}

void IN_MenuMouseRelease(void)
{
    if (g_sdl_window != NULL)
    {
        SDL_SetWindowMouseGrab(g_sdl_window, false);
        SDL_SetWindowRelativeMouseMode(g_sdl_window, false);
        SDL_GetRelativeMouseState(NULL, NULL);
    }
    old_mouse_x = old_mouse_y = 0;
    mouse_x = mouse_y = 0;
    mx_accum = my_accum = 0;

    /* Never expose the Windows cursor while the game is fullscreen. */
    if (vid_fullscreen != NULL && vid_fullscreen->value != 0.0f)
        SDL_HideCursor();
    else
        SDL_ShowCursor();
}
