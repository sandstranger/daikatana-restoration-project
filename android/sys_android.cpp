/*
 * sys_android.cpp -- base/win32/sys_win.cpp on Android: SDL_main instead of WinMain, the system layer of the game,
 * and what the launcher asks the game about its state (JNA, from the java side's thread).
 */
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <android/log.h>
#include <atomic>
#if defined(DK_HOST_BUILD) && defined(__has_feature)
#if __has_feature(address_sanitizer)
#include <sanitizer/common_interface_defs.h>
#endif
#endif

#include "qcommon.h"
#include "client.h"
#include "../dk_/daikatana.h"
#include "../client/input.h"

#define DK_LOG_TAG "Daikatana"

qboolean s_win95;
int starttime;
int ActiveApp = true;
qboolean Minimized;

unsigned sys_frame_time;

#define MAX_NUM_ARGVS 128

int argc;
char *argv[MAX_NUM_ARGVS];

extern int bAppActive;

HINSTANCE global_hInstance;

/*
===============================================================================

What the launcher asks (needToShowScreenControls & co.). The answers are worked out on the game's thread after
every frame and only read on the java side's thread.

===============================================================================
*/
static std::atomic<int> g_showScreenControls{0};
static std::atomic<int> g_invokeMouseButtonsEvents{1};
static std::atomic<int> g_mouseCursorCanBeDrawn{0};
static std::atomic<int> g_attackButtonIsEnter{0};

class CInterfaceInputField;
CInterfaceInputField *CurrentlyEditingField();	// dk_menu_controls.cpp

static void Sys_UpdateLauncherQueries(void)
{
    // the on-screen controls in a level whenever no menu is up: over the console and the chat line too, as FTEQW's
    // (they hid with the console the console button opened: no keyboard to type with, no button to close it)
    const bool inGame = cls.state == ca_active && cl.refresh_prepped && cls.key_dest != key_menu;
    g_showScreenControls.store(inGame ? 1 : 0, std::memory_order_relaxed);
    // the menus are driven by the mouse: the launcher turns taps into clicks there
    g_invokeMouseButtonsEvents.store(inGame ? 0 : 1, std::memory_order_relaxed);
    // the launcher's own cursor (its "show mouse cursor" option) over the menus, which the mouse drives
    g_mouseCursorCanBeDrawn.store(cls.key_dest == key_menu ? 1 : 0, std::memory_order_relaxed);
    // the on-screen fire button sends Enter while text is typed - the console, the chat line, a menu's text
    // field: it was Ctrl there (the game's attack) or the left mouse button (the menus' click), nothing sent
    // the line
    const bool typing = cls.key_dest == key_console || cls.key_dest == key_message ||
                        (cls.key_dest == key_menu && CurrentlyEditingField() != NULL);
    g_attackButtonIsEnter.store(typing ? 1 : 0, std::memory_order_relaxed);
}

// The answers are ints: JNA reads a java 'boolean' result as a 32 bit int, of a C 'bool' only the low byte is
// defined on arm64.
extern "C" {
__attribute__((used)) __attribute__((visibility("default")))
int needToShowScreenControls(void)
{
    return g_showScreenControls.load(std::memory_order_relaxed);
}

__attribute__((used)) __attribute__((visibility("default")))
int needToInvokeMouseButtonsEvents(void)
{
    return g_invokeMouseButtonsEvents.load(std::memory_order_relaxed);
}

__attribute__((used)) __attribute__((visibility("default")))
int MouseCursorCanBeDrawn(void)
{
    return g_mouseCursorCanBeDrawn.load(std::memory_order_relaxed);
}

__attribute__((used)) __attribute__((visibility("default")))
int AttackButtonIsEnter(void)
{
    return g_attackButtonIsEnter.load(std::memory_order_relaxed);
}

// SDL3 re-reads its game controller list itself when one is connected
__attribute__((used)) __attribute__((visibility("default")))
int needToReInitGameControllers(void)
{
    return 0;
}
}

/*
===============================================================================

SYSTEM IO

===============================================================================
*/

void Sys_Warning(char *msg, ...)
{
    va_list argptr;
    char text[1024];

    va_start(argptr, msg);
    vsnprintf(text, sizeof(text), msg, argptr);
    va_end(argptr);

    __android_log_print(ANDROID_LOG_WARN, DK_LOG_TAG, "%s", text);
}

/* The way out of the process once the engine has shut down (configs written, files closed). On Android the game
 * shares its process with the launcher's UI: exit() runs every library's static destructors (__cxa_finalize) while
 * the UI's own threads still draw (hwui) - they then lock a destroyed mutex of the system's graphics libraries
 * (FORTIFY abort in hwuiTask) or reach a freed object (SIGSEGV in SDLActivity): a crash at every quit. _exit ends
 * the process without them, stdio flushed first. The host build keeps exit(): its sanitizers report from there. */
[[noreturn]] static void Sys_ExitProcess(int code)
{
#ifdef __ANDROID__
    fflush(NULL);
    _exit(code);
#else
    exit(code);
#endif
}

void Sys_Error(char *error, ...)
{
    va_list argptr;
    char text[1024];

    va_start(argptr, error);
    vsnprintf(text, sizeof(text), error, argptr);
    va_end(argptr);

    __android_log_print(ANDROID_LOG_ERROR, DK_LOG_TAG, "Sys_Error: %s", text);
#if defined(DK_HOST_BUILD) && defined(__has_feature)
#if __has_feature(address_sanitizer)
    // the host build's sanitizer runs: where the error came from
    __sanitizer_print_stack_trace();
#endif
#endif

    CL_Shutdown();
    Qcommon_Shutdown();

    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Daikatana", text, NULL);
    Sys_ExitProcess(1);
}

extern cvar_t *no_shutdown;

void Sys_Quit(void)
{
    CL_Shutdown();
    Qcommon_Shutdown();
    Sys_ExitProcess(0);
}

void WinError(void)
{
    __android_log_print(ANDROID_LOG_ERROR, DK_LOG_TAG, "WinError: %s", strerror(errno));
}

char *Sys_ScanForCD(void)
{
    return NULL;
}

void Sys_CopyProtect(void)
{
}

void Sys_Init(void)
{
}

char *Sys_ConsoleInput(void)
{
    return NULL;
}

// Every console line also goes to logcat (tag Daikatana): the Windows build echoed it only on a dedicated server
// console, there is no other way to read it here.
void Sys_ConsoleOutput(char *string)
{
    static char line[1024];
    static size_t length;

    if (!string)
        return;

    for (const char *p = string; *p; p++)
    {
        // the console's color codes
        if ((unsigned char)*p < 32 && *p != '\n' && *p != '\t')
            continue;
        if (*p == '\n' || length + 1 >= sizeof(line))
        {
            line[length] = 0;
            __android_log_write(ANDROID_LOG_INFO, DK_LOG_TAG, line);
            length = 0;
            if (*p == '\n')
                continue;
        }
        line[length++] = *p;
    }
}

void Sys_SendKeyEvents(void)
{
    IN_PumpEvents();

    // grab frame time
    sys_frame_time = timeGetTime();
}

char *Sys_GetClipboardData(void)
{
    char *data = NULL;
    char *cliptext = SDL_GetClipboardText();

    if (cliptext)
    {
        if (cliptext[0])
        {
            data = (char *)X_Malloc(strlen(cliptext) + 1, MEM_TAG_MISC);
            strcpy(data, cliptext);
        }
        SDL_free(cliptext);
    }
    return data;
}

void Sys_AppActivate(void)
{
}

void Sys_Minimize(void)
{
}

/*
===============================================================================

mp_launch.cpp: mplayer.com and the web pages of the multiplayer and demo menus

===============================================================================
*/

int LaunchMplayer(void)
{
    return FALSE;
}

int LaunchBrowser(char *url)
{
    char address[512];

    if (!url || !*url)
        return FALSE;
    if (strstr(url, "://"))
        Com_sprintf(address, sizeof(address), "%s", url);
    else
        Com_sprintf(address, sizeof(address), "http://%s", url);
    return SDL_OpenURL(address) ? TRUE : FALSE;
}

/*
========================================================================

PHYSICS DLL (libdk_physics.so, android/dk_platform.cpp maps the names)

========================================================================
*/

static HINSTANCE game_library;

void Sys_UnloadPhysicsDLL(void)
{
    if (!FreeLibrary(game_library))
        Com_Error(ERR_FATAL, "FreeLibrary failed for game library");

    game_library = NULL;
}

void Sys_GetPhysicsDLLName(char *dllName)
{
    int i;
    char temp[MAX_OSPATH];

    for (i = 0; i < EXEGetArgc(); i++)
    {
        Com_sprintf(temp, sizeof(temp), "%s", EXEGetArgv(i));
        temp[4] = 0x00;

        if (!stricmp(temp, "-dll") && i + 1 < EXEGetArgc())
        {
            Com_sprintf(temp, sizeof(temp), "%s", EXEGetArgv(i + 1));

            //	this command is a -dll override
            if (strlen(temp) >= strlen(gamename) && !stricmp(temp + strlen(temp) - strlen(gamename), gamename))
            {
                strcpy(dllName, temp);
                return;
            }
        }
    }

    Com_sprintf(dllName, MAX_OSPATH, "%s/%s", dk_dllDir, gamename);
}

void *Sys_GetGameAPI(void *parms)
{
    void *(*GetGameAPI)(void *);
    char name[MAX_OSPATH];

    if (game_library)
        Com_Error(ERR_FATAL, "Sys_GetGameAPI without Sys_UnloadingGame");

    Sys_GetPhysicsDLLName(name);

    game_library = LoadLibrary(name);
    if (!game_library)
    {
        Com_DPrintf("Could not find PHYSICS.DLL at %s.\n", name);
        return NULL;
    }

    GetGameAPI = (void *(*)(void *))GetProcAddress(game_library, "GetGameAPI");
    if (!GetGameAPI)
    {
        Com_DPrintf("GetProcAddress failed for GetGameAPI\n");
        Sys_UnloadPhysicsDLL();
        return NULL;
    }

    //	call physics.dll init function, which will load up other DLLs
    return GetGameAPI(parms);
}

//=======================================================================

/*
==================
The activity's lifecycle (an SDL event watch: called on the java side's thread as the events happen)

While the app is in the background SDL holds the game thread in its event pump. The game's clock (timeGetTime in
dk_platform) leaves that time out: back in the foreground it goes on from the last time the game read, so the frame
that was running then does not take the time away as its frame time (the server would run its game frames back to
back to catch up), and no absolute time of the game jumps by it (a pause longer than cl_timeout made the client drop
the local server and connect again into the running game). The clock keeps running until then: SDL blocks the game
thread only at its next event pump, and a stopped clock kept SDL_main waiting for the next millisecond before it.
==================
*/
static bool SDLCALL Sys_AndroidLifecycleWatch(void *userdata, SDL_Event *event)
{
    (void)userdata;
    switch (event->type)
    {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        DK_Android_SetInBackground(1);
        __android_log_write(ANDROID_LOG_INFO, DK_LOG_TAG, "entering the background");
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        DK_Android_SetInBackground(0);
        __android_log_write(ANDROID_LOG_INFO, DK_LOG_TAG, "back in the foreground");
        break;
    default:
        break;
    }
    return true;
}

/*
==================
SDL_main
==================
*/
extern "C" int SDL_main(int sdl_argc, char *sdl_argv[])
{
    int time, oldtime, newtime;

    // The game reads and writes its "data" folder relative to the folder it runs in (basedir "."), like the
    // Windows release started from its install folder.
    const char *gameDataPath = DK_Android_GetGameDataPath();
    if (gameDataPath && *gameDataPath && chdir(gameDataPath) != 0)
        __android_log_print(ANDROID_LOG_ERROR, DK_LOG_TAG, "chdir(%s): %s", gameDataPath, strerror(errno));

    argc = 1;
    argv[0] = (char *)"daikatana";
    for (int i = 1; i < sdl_argc && argc < MAX_NUM_ARGVS; i++)
    {
        if (sdl_argv[i] && sdl_argv[i][0])
            argv[argc++] = sdl_argv[i];
    }

    SDL_AddEventWatch(Sys_AndroidLifecycleWatch, NULL);

    Qcommon_Init(argc, argv);
    oldtime = Sys_Milliseconds();

    while (1)
    {
        // WinMain waited in a loop until a millisecond went by: sleep through it instead
        do
        {
            newtime = Sys_Milliseconds();
            time = newtime - oldtime;
            if (time < 1)
                SDL_DelayNS(250000);
        } while (time < 1);

        Qcommon_Frame(time);
        oldtime = newtime;

        Sys_UpdateLauncherQueries();
    }

    // never gets here
    return 0;
}
