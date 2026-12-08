/*
 * input_harness.c -- input for the host build's sanitizer runs (android/host): LD_PRELOAD'ed, it counts frames by
 * SDL_GL_SwapWindow and at the frames a script names feeds the game real SDL input, through the paths the
 * platform's own input takes: key and mouse button events (SDL_PushEvent), mouse motion (SDL_WarpMouseInWindow, so
 * that SDL's relative mouse state moves as well), a virtual gamepad attached and detached (SDL raises the hotplug
 * events), its axes and buttons.
 *
 * DK_INPUT_SCRIPT=<file>, one step per line: <frame> <command> [args]
 *   start <file>                         (no frame) the frames are counted from the first one that file exists in,
 *                                        relative to the game's folder: the cfg writes it once the level is loaded
 *                                        (condump after "map": those commands run when the client is in the game),
 *                                        so the frames do not depend on how long the load took (ASan, qemu)
 *   wait <file>                          the frames stop counting until that file exists (after a level loaded
 *                                        again: "load x;condump y" - the commands after a load run once the client
 *                                        is back in the game)
 *   key <scancode name> down|up|tap     (SDL_GetScancodeFromName: "W", "Grave", "Return", "Up", "Left Ctrl", ...)
 *   type <text>                          taps of the keys of the text (letters, digits, space, - _ . / ;)
 *   mmove <dx> <dy>    mbutton <1|2|3> down|up|tap    wheel <n>
 *   mtap <x> <y>                         a tap as SDL turns a touch into the mouse: the cursor jumps to (x, y) and
 *                                        the left button goes down in the same batch of events, up 2 frames later
 *   padattach    paddetach    padaxis <0..5> <-32768..32767>    padbutton <0..14> down|up|tap
 *   log <text>
 * A tap's release comes 2 frames later. Every step is logged to stderr ("[input] ...").
 */
#define _GNU_SOURCE
#include <SDL3/SDL.h>
#include <ctype.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct
{
    int frame;
    char cmd[16];
    char args[200];
} step_t;

#define MAX_STEPS 8192
static step_t steps[MAX_STEPS];
static int step_count = -1;
static int next_step;
static int frame;
static char start_file[256];
static char wait_file[256];

typedef struct
{
    int frame;
    int kind;   /* 0 key, 1 mouse button, 2 pad button */
    int code;
} release_t;
#define MAX_RELEASES 256
static release_t releases[MAX_RELEASES];
static int release_count;

static SDL_JoystickID pad_id;
static SDL_Joystick *pad;
static float mouse_x = 320.0f, mouse_y = 240.0f;

static void load_script(void)
{
    const char *path = getenv("DK_INPUT_SCRIPT");
    FILE *f;
    char line[256];

    step_count = 0;
    if (!path || !(f = fopen(path, "r")))
    {
        fprintf(stderr, "[input] no script (%s)\n", path ? path : "DK_INPUT_SCRIPT unset");
        return;
    }
    while (fgets(line, sizeof(line), f) && step_count < MAX_STEPS)
    {
        step_t *s = &steps[step_count];
        int n = 0;

        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#')
            continue;
        if (!strncmp(line, "start ", 6))
        {
            snprintf(start_file, sizeof(start_file), "%s", line + 6);
            remove(start_file);     /* a previous run's */
            continue;
        }
        s->args[0] = 0;
        if (sscanf(line, "%d %15s %n", &s->frame, s->cmd, &n) >= 2)
        {
            if (n > 0)
                snprintf(s->args, sizeof(s->args), "%s", line + n);
            if (!strcmp(s->cmd, "wait"))
                remove(s->args);    /* a previous run's */
            step_count++;
        }
    }
    fclose(f);
    fprintf(stderr, "[input] %d steps from %s%s%s\n", step_count, path, start_file[0] ? ", starting when there is " : "",
        start_file);
}

static void later(int kind, int code)
{
    if (release_count < MAX_RELEASES)
    {
        releases[release_count].frame = frame + 2;
        releases[release_count].kind = kind;
        releases[release_count].code = code;
        release_count++;
    }
}

static void send_key(SDL_Window *window, SDL_Scancode sc, bool down)
{
    SDL_Event ev;

    SDL_zero(ev);
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.timestamp = SDL_GetTicksNS();
    ev.key.windowID = window ? SDL_GetWindowID(window) : 0;
    ev.key.scancode = sc;
    ev.key.key = SDL_GetKeyFromScancode(sc, SDL_KMOD_NONE, false);
    ev.key.down = down;
    SDL_PushEvent(&ev);
}

static void send_button(SDL_Window *window, int button, bool down)
{
    SDL_Event ev;

    SDL_zero(ev);
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.timestamp = SDL_GetTicksNS();
    ev.button.windowID = window ? SDL_GetWindowID(window) : 0;
    ev.button.button = (Uint8)button;
    ev.button.down = down;
    ev.button.clicks = 1;
    ev.button.x = mouse_x;
    ev.button.y = mouse_y;
    SDL_PushEvent(&ev);
}

static SDL_Scancode char_scancode(char c, bool *shift)
{
    *shift = c == '_' || (c >= 'A' && c <= 'Z');
    if (c >= 'a' && c <= 'z')
        return (SDL_Scancode)(SDL_SCANCODE_A + (c - 'a'));
    if (c >= 'A' && c <= 'Z')
        return (SDL_Scancode)(SDL_SCANCODE_A + (c - 'A'));
    if (c >= '1' && c <= '9')
        return (SDL_Scancode)(SDL_SCANCODE_1 + (c - '1'));
    switch (c)
    {
    case '0': return SDL_SCANCODE_0;
    case ' ': return SDL_SCANCODE_SPACE;
    case '-': case '_': return SDL_SCANCODE_MINUS;
    case '.': return SDL_SCANCODE_PERIOD;
    case '/': return SDL_SCANCODE_SLASH;
    case ';': return SDL_SCANCODE_SEMICOLON;
    default: return SDL_SCANCODE_UNKNOWN;
    }
}

static void pad_attach(void)
{
    SDL_VirtualJoystickDesc desc;

    if (pad)
        return;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.vendor_id = 0x045E;
    desc.product_id = 0x0B12;
    desc.naxes = 6;
    desc.nbuttons = 15;
    desc.button_mask = 0x7FFF;
    desc.axis_mask = 0x3F;
    desc.name = "dksan virtual gamepad";
    pad_id = SDL_AttachVirtualJoystick(&desc);
    pad = pad_id ? SDL_OpenJoystick(pad_id) : NULL;
    fprintf(stderr, "[input] pad attached: id %u %s\n", (unsigned)pad_id, pad ? "open" : SDL_GetError());
}

static void pad_detach(void)
{
    if (!pad)
        return;
    SDL_CloseJoystick(pad);
    SDL_DetachVirtualJoystick(pad_id);
    pad = NULL;
    pad_id = 0;
    fprintf(stderr, "[input] pad detached\n");
}

static void run_step(SDL_Window *window, const step_t *s)
{
    char a[64] = "", b[64] = "";

    fprintf(stderr, "[input] frame %d: %s %s\n", frame, s->cmd, s->args);
    if (!strcmp(s->cmd, "key"))
    {
        /* the scancode name may have spaces: the last word is down|up|tap */
        char name[160];
        char *last;
        SDL_Scancode sc;

        snprintf(name, sizeof(name), "%s", s->args);
        last = strrchr(name, ' ');
        if (!last)
            return;
        *last++ = 0;
        sc = SDL_GetScancodeFromName(name);
        if (sc == SDL_SCANCODE_UNKNOWN)
        {
            fprintf(stderr, "[input] unknown key %s\n", name);
            return;
        }
        if (!strcmp(last, "up"))
            send_key(window, sc, false);
        else
        {
            send_key(window, sc, true);
            if (!strcmp(last, "tap"))
                later(0, sc);
        }
    }
    else if (!strcmp(s->cmd, "wait"))
        snprintf(wait_file, sizeof(wait_file), "%s", s->args);
    else if (!strcmp(s->cmd, "type"))
    {
        /* down and up of each character in this frame, in order */
        for (const char *p = s->args; *p; p++)
        {
            bool shift;
            SDL_Scancode sc = char_scancode(*p, &shift);
            if (sc != SDL_SCANCODE_UNKNOWN)
            {
                if (shift)
                    send_key(window, SDL_SCANCODE_LSHIFT, true);
                send_key(window, sc, true);
                send_key(window, sc, false);
                if (shift)
                    send_key(window, SDL_SCANCODE_LSHIFT, false);
            }
        }
    }
    else if (!strcmp(s->cmd, "mmove"))
    {
        float dx = 0, dy = 0;
        sscanf(s->args, "%f %f", &dx, &dy);
        mouse_x += dx;
        mouse_y += dy;
        if (mouse_x < 0) mouse_x = 0;
        if (mouse_y < 0) mouse_y = 0;
        if (window)
            SDL_WarpMouseInWindow(window, mouse_x, mouse_y);
    }
    else if (!strcmp(s->cmd, "mtap"))
    {
        float x = mouse_x, y = mouse_y;
        sscanf(s->args, "%f %f", &x, &y);
        mouse_x = x;
        mouse_y = y;
        if (window)
            SDL_WarpMouseInWindow(window, mouse_x, mouse_y);
        send_button(window, 1, true);
        later(1, 1);
    }
    else if (!strcmp(s->cmd, "mbutton"))
    {
        int button = 1;
        sscanf(s->args, "%d %63s", &button, a);
        if (!strcmp(a, "up"))
            send_button(window, button, false);
        else
        {
            send_button(window, button, true);
            if (!strcmp(a, "tap"))
                later(1, button);
        }
    }
    else if (!strcmp(s->cmd, "wheel"))
    {
        SDL_Event ev;
        float n = 1;
        sscanf(s->args, "%f", &n);
        SDL_zero(ev);
        ev.type = SDL_EVENT_MOUSE_WHEEL;
        ev.wheel.timestamp = SDL_GetTicksNS();
        ev.wheel.windowID = window ? SDL_GetWindowID(window) : 0;
        ev.wheel.y = n;
        ev.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
        SDL_PushEvent(&ev);
    }
    else if (!strcmp(s->cmd, "padattach"))
        pad_attach();
    else if (!strcmp(s->cmd, "paddetach"))
        pad_detach();
    else if (!strcmp(s->cmd, "padaxis"))
    {
        int axis = 0, value = 0;
        sscanf(s->args, "%d %d", &axis, &value);
        if (pad)
            SDL_SetJoystickVirtualAxis(pad, axis, (Sint16)(value < -32768 ? -32768 : value > 32767 ? 32767 : value));
    }
    else if (!strcmp(s->cmd, "padbutton"))
    {
        int button = 0;
        sscanf(s->args, "%d %63s", &button, b);
        if (pad)
        {
            SDL_SetJoystickVirtualButton(pad, button, strcmp(b, "up") != 0);
            if (!strcmp(b, "tap"))
                later(2, button);
        }
    }
    else if (!strcmp(s->cmd, "log"))
    {
        /* (logged above) */
    }
    else
        fprintf(stderr, "[input] unknown command %s\n", s->cmd);
}

static void run_frame(SDL_Window *window)
{
    int i;

    if (step_count < 0)
        load_script();
    if (start_file[0])
    {
        if (access(start_file, F_OK) != 0)
            return;
        fprintf(stderr, "[input] %s: the script starts\n", start_file);
        start_file[0] = 0;
    }
    if (wait_file[0])
    {
        if (access(wait_file, F_OK) != 0)
            return;
        fprintf(stderr, "[input] %s: the script goes on\n", wait_file);
        wait_file[0] = 0;
    }
    frame++;
    for (i = 0; i < release_count;)
    {
        if (releases[i].frame <= frame)
        {
            if (releases[i].kind == 0)
                send_key(window, (SDL_Scancode)releases[i].code, false);
            else if (releases[i].kind == 1)
                send_button(window, releases[i].code, false);
            else if (pad)
                SDL_SetJoystickVirtualButton(pad, releases[i].code, false);
            releases[i] = releases[--release_count];
        }
        else
            i++;
    }
    while (next_step < step_count && steps[next_step].frame <= frame)
        run_step(window, &steps[next_step++]);
}

bool SDL_GL_SwapWindow(SDL_Window *window)
{
    static bool (*real)(SDL_Window *);

    if (!real)
        real = (bool (*)(SDL_Window *))dlsym(RTLD_NEXT, "SDL_GL_SwapWindow");
    bool result = real ? real(window) : false;
    run_frame(window);
    return result;
}
