/*
 * dk_platform.cpp -- libdk_platform.so: the Win32 functions of dk_android_compat.h and the settings the launcher
 * passes in, one copy for the whole process. The game (libdaikatana.so) and every library it loads like a DLL
 * (libdk_physics.so, libdk_world.so, libdk_weapons.so, libdk_gce.so, libdk_ref_gl.so, libdk_audio.so) link to it.
 */
// DK_PLATFORM_IMPLEMENTATION comes from Android.cmake: the compat header is force-included before this line
#include "dk_android_compat.h"

#include <SDL3/SDL.h>
#include <android/log.h>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <link.h>
#include <pthread.h>
#include <time.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#define DK_LOG_TAG "Daikatana"

/* ---------------------------------------------------------------------------------------------------------------
 * Settings from the launcher (JNA, set before SDL_main runs; read by the game and the renderer)
 * ------------------------------------------------------------------------------------------------------------- */
static std::atomic<int> g_useGLES2{0};
static std::atomic<int> g_onScreenControlsEnabled{0};
// the launcher's frame pacing target (its framePacingTargetFPS, as the other engines take it): the client draws that
// many frames a second (CL_Frame), Swappy presents them
static std::atomic<int> g_targetFps{60};
static std::mutex &g_settingsMutex = *new std::mutex;     // never destroyed: read by threads still running at exit()
static std::string &g_gameDataPath = *new std::string;
static std::string &g_controllerDBPath = *new std::string;

extern "C" {

// (an int: JNA passes a java 'boolean' as a 32 bit int)
DK_PLATFORM_API void setUseGLES2_0State(const int useGLES2_0) {
    g_useGLES2.store(useGLES2_0 != 0, std::memory_order_relaxed);
}

DK_PLATFORM_API void setPathToSDLControllerDB(const char *pathToSDLControllerDB) {
    std::lock_guard<std::mutex> lock(g_settingsMutex);
    g_controllerDBPath = pathToSDLControllerDB ? pathToSDLControllerDB : "";
}

// whether the launcher draws its on-screen controls: then the game reads only their virtual gamepad, otherwise
// the real pads (base/client/in_sdl3.cpp)
DK_PLATFORM_API void updateOnScreenControlsState(const int enabled) {
    g_onScreenControlsEnabled.store(enabled != 0, std::memory_order_relaxed);
}

int DK_Android_OnScreenControlsEnabled(void) {
    return g_onScreenControlsEnabled.load(std::memory_order_relaxed);
}

// the launcher's frame pacing settings, before the start
DK_PLATFORM_API void setTargetFPS(const int targetFPS) {
    g_targetFps.store(targetFPS, std::memory_order_relaxed);
}

int DK_Android_TargetFps(void) {
    return g_targetFps.load(std::memory_order_relaxed);
}

// the game's folder: the one holding "data" (and the Windows release's dlls folder, which is not used here)
DK_PLATFORM_API void setPathToResources(const char *pathToGameData) {
    std::lock_guard<std::mutex> lock(g_settingsMutex);
    g_gameDataPath = pathToGameData ? pathToGameData : "";
}

int DK_Android_UseGLES2(void) {
    return g_useGLES2.load(std::memory_order_relaxed);
}

static const char *CopySetting(const std::string &value) {
    // the game keeps the pointer: one copy per call site would leak, the strings are set once before the start
    static thread_local std::string copy;
    std::lock_guard<std::mutex> lock(g_settingsMutex);
    copy = value;
    return copy.c_str();
}

const char *DK_Android_GetGameDataPath(void) { return CopySetting(g_gameDataPath); }
const char *DK_Android_GetControllerDBPath(void) { return CopySetting(g_controllerDBPath); }

/* ---------------------------------------------------------------------------------------------------------------
 * Strings
 * ------------------------------------------------------------------------------------------------------------- */
int dk_memicmp(const void *a, const void *b, size_t count) {
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    for (size_t i = 0; i < count; i++) {
        const int ca = tolower(pa[i]);
        const int cb = tolower(pb[i]);
        if (ca != cb) {
            return ca - cb;
        }
    }
    return 0;
}

char *dk_strlwr(char *s) {
    for (char *p = s; p && *p; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    return s;
}

char *dk_strupr(char *s) {
    for (char *p = s; p && *p; p++) {
        *p = (char)toupper((unsigned char)*p);
    }
    return s;
}

char *dk_strrev(char *s) {
    if (!s) {
        return s;
    }
    size_t n = strlen(s);
    for (size_t i = 0; i < n / 2; i++) {
        char c = s[i];
        s[i] = s[n - 1 - i];
        s[n - 1 - i] = c;
    }
    return s;
}

static char *UnsignedToString(unsigned long long value, bool negative, char *buf, int radix) {
    char tmp[72];
    int len = 0;
    if (radix < 2 || radix > 36) {
        radix = 10;
    }
    do {
        const int digit = (int)(value % (unsigned)radix);
        tmp[len++] = (char)(digit < 10 ? '0' + digit : 'a' + digit - 10);
        value /= (unsigned)radix;
    } while (value && len < (int)sizeof(tmp));
    char *out = buf;
    if (negative) {
        *out++ = '-';
    }
    while (len) {
        *out++ = tmp[--len];
    }
    *out = 0;
    return buf;
}

char *dk_itoa(int value, char *buf, int radix) {
    // MSVC: only base 10 is signed, other bases print the two's complement
    if (radix == 10 && value < 0) {
        return UnsignedToString((unsigned long long)(-(long long)value), true, buf, radix);
    }
    return UnsignedToString((unsigned)value, false, buf, radix);
}

char *dk_ltoa(long value, char *buf, int radix) {
    // a Win32 long is 32 bit
    return dk_itoa((int)value, buf, radix);
}

char *dk_ultoa(unsigned long value, char *buf, int radix) {
    return UnsignedToString((uint32_t)value, false, buf, radix);
}

void _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext) {
    if (drive) {
        *drive = 0;
    }
    if (dir) {
        *dir = 0;
    }
    if (fname) {
        *fname = 0;
    }
    if (ext) {
        *ext = 0;
    }
    if (!path) {
        return;
    }
    if (path[0] && path[1] == ':') {
        if (drive) {
            drive[0] = path[0];
            drive[1] = ':';
            drive[2] = 0;
        }
        path += 2;
    }
    const char *lastSlash = nullptr;
    for (const char *p = path; *p; p++) {
        if (*p == '/' || *p == '\\') {
            lastSlash = p;
        }
    }
    const char *name = lastSlash ? lastSlash + 1 : path;
    if (dir && lastSlash) {
        const size_t n = (size_t)(name - path);
        memcpy(dir, path, n);
        dir[n] = 0;
    }
    const char *dot = strrchr(name, '.');
    if (!dot) {
        dot = name + strlen(name);
    }
    if (fname) {
        const size_t n = (size_t)(dot - name);
        memcpy(fname, name, n);
        fname[n] = 0;
    }
    if (ext) {
        strcpy(ext, dot);
    }
}

void _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext) {
    path[0] = 0;
    if (drive && *drive) {
        strcat(path, drive);
    }
    if (dir && *dir) {
        strcat(path, dir);
        const char last = dir[strlen(dir) - 1];
        if (last != '/' && last != '\\') {
            strcat(path, "/");
        }
    }
    if (fname) {
        strcat(path, fname);
    }
    if (ext && *ext) {
        if (*ext != '.') {
            strcat(path, ".");
        }
        strcat(path, ext);
    }
}

/* ---------------------------------------------------------------------------------------------------------------
 * Paths: '\' separators and the case of the Windows file system
 * ------------------------------------------------------------------------------------------------------------- */
static void NormalizeSlashes(const char *path, std::string &out) {
    out.clear();
    out.reserve(strlen(path));
    for (const char *p = path; *p; p++) {
        const char c = (*p == '\\') ? '/' : *p;
        // "a//b" from "%s/%s" with a trailing '/' in the first part
        if (c == '/' && !out.empty() && out.back() == '/') {
            continue;
        }
        out.push_back(c);
    }
}

// The path as it exists, each component looked up ignoring case when it does not exist as given. The components
// after the first missing one are kept as given (a file about to be created).
static std::string ResolveCase(const char *path) {
    std::string normalized;
    NormalizeSlashes(path, normalized);
    if (normalized.empty() || access(normalized.c_str(), F_OK) == 0) {
        return normalized;
    }

    std::string result;
    size_t pos = 0;
    if (normalized[0] == '/') {
        result = "/";
        pos = 1;
    }
    bool missing = false;
    while (pos <= normalized.size()) {
        size_t next = normalized.find('/', pos);
        if (next == std::string::npos) {
            next = normalized.size();
        }
        const std::string component = normalized.substr(pos, next - pos);
        pos = next + 1;
        if (component.empty()) {
            continue;
        }
        std::string candidate = result;
        if (!candidate.empty() && candidate.back() != '/') {
            candidate.push_back('/');
        }
        if (!missing && component != "." && component != "..") {
            const std::string exact = candidate + component;
            if (access(exact.c_str(), F_OK) != 0) {
                DIR *dir = opendir(result.empty() ? "." : result.c_str());
                std::string found;
                if (dir) {
                    while (struct dirent *entry = readdir(dir)) {
                        if (strcasecmp(entry->d_name, component.c_str()) == 0) {
                            found = entry->d_name;
                            break;
                        }
                    }
                    closedir(dir);
                }
                if (!found.empty()) {
                    result = candidate + found;
                    continue;
                }
                missing = true;
            }
        }
        result = candidate + component;
    }
    return result;
}

const char *dk_resolve_path(const char *path, char *buf, size_t bufSize) {
    if (!path || !buf || bufSize == 0) {
        return path;
    }
    const std::string resolved = ResolveCase(path);
    if (resolved.size() + 1 > bufSize) {
        return path;
    }
    memcpy(buf, resolved.c_str(), resolved.size() + 1);
    return buf;
}

FILE *dk_fopen(const char *path, const char *mode) {
    if (!path) {
        errno = EINVAL;
        return nullptr;
    }
    const std::string resolved = ResolveCase(path);
    return fopen(resolved.c_str(), mode);
}

int dk_access(const char *path, int mode) {
    if (!path) {
        return -1;
    }
    // Windows' 6 (read + write) and 0 (exists) are the POSIX values, 2 is W_OK, 4 is R_OK
    return access(ResolveCase(path).c_str(), mode & (R_OK | W_OK | F_OK));
}

int dk_mkdir(const char *path) {
    if (!path) {
        return -1;
    }
    return mkdir(ResolveCase(path).c_str(), 0777);
}

DWORD GetFileAttributesA(const char *path) {
    struct stat st;
    if (!path || stat(ResolveCase(path).c_str(), &st) != 0) {
        return INVALID_FILE_ATTRIBUTES;
    }
    DWORD attributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    if (!(st.st_mode & S_IWUSR)) {
        attributes |= FILE_ATTRIBUTE_READONLY;
    }
    return attributes;
}

BOOL CopyFileA(const char *from, const char *to, BOOL failIfExists) {
    if (!from || !to) {
        return FALSE;
    }
    const std::string source = ResolveCase(from);
    const std::string target = ResolveCase(to);
    if (failIfExists && access(target.c_str(), F_OK) == 0) {
        return FALSE;
    }
    FILE *in = fopen(source.c_str(), "rb");
    if (!in) {
        return FALSE;
    }
    FILE *out = fopen(target.c_str(), "wb");
    if (!out) {
        fclose(in);
        return FALSE;
    }
    char buffer[64 * 1024];
    size_t n;
    bool ok = true;
    while ((n = fread(buffer, 1, sizeof(buffer), in)) > 0) {
        if (fwrite(buffer, 1, n, out) != n) {
            ok = false;
            break;
        }
    }
    fclose(in);
    if (fclose(out) != 0) {
        ok = false;
    }
    return ok ? TRUE : FALSE;
}

BOOL DeleteFileA(const char *path) {
    return (path && unlink(ResolveCase(path).c_str()) == 0) ? TRUE : FALSE;
}

BOOL CreateDirectoryA(const char *path, void *security) {
    (void)security;
    return (path && dk_mkdir(path) == 0) ? TRUE : FALSE;
}

DWORD GetCurrentDirectoryA(DWORD size, char *buf) {
    char cwd[PATH_MAX];
    if (!getcwd(cwd, sizeof(cwd))) {
        return 0;
    }
    const DWORD length = (DWORD)strlen(cwd);
    if (!buf || size <= length) {
        return length + 1;
    }
    memcpy(buf, cwd, length + 1);
    return length;
}

/* ---------------------------------------------------------------------------------------------------------------
 * FindFirstFile / _findfirst: "dir\\*.ext" (the pattern ignores case like Windows)
 * ------------------------------------------------------------------------------------------------------------- */
struct DKFind {
    std::string dir;
    std::string pattern;
    bool noExtension = false;   // the pattern ended in a dot: only the names without one
    DIR *handle = nullptr;
};

static void FileTimeFromUnix(time_t t, FILETIME *ft) {
    // 100 ns intervals since 1601-01-01
    const uint64_t value = ((uint64_t)t + 11644473600ULL) * 10000000ULL;
    ft->dwLowDateTime = (DWORD)value;
    ft->dwHighDateTime = (DWORD)(value >> 32);
}

static bool FindNextEntry(DKFind *find, std::string &name, struct stat &st) {
    while (struct dirent *entry = readdir(find->handle)) {
        if (fnmatch(find->pattern.c_str(), entry->d_name, FNM_CASEFOLD) != 0) {
            continue;
        }
        if (find->noExtension && strchr(entry->d_name, '.')) {
            continue;
        }
        const std::string full = (find->dir.empty() ? std::string(".") : find->dir) + "/" + entry->d_name;
        if (stat(full.c_str(), &st) != 0) {
            continue;
        }
        name = entry->d_name;
        return true;
    }
    return false;
}

static DKFind *OpenFind(const char *pattern) {
    if (!pattern) {
        return nullptr;
    }
    std::string normalized;
    NormalizeSlashes(pattern, normalized);
    const size_t slash = normalized.rfind('/');
    auto *find = new DKFind;
    if (slash == std::string::npos) {
        find->pattern = normalized;
    } else {
        find->dir = ResolveCase(normalized.substr(0, slash).c_str());
        if (find->dir.empty()) {
            find->dir = "/";
        }
        find->pattern = normalized.substr(slash + 1);
    }
    // "*.*" is every file on Windows, also the ones without a dot
    if (find->pattern == "*.*") {
        find->pattern = "*";
    }
    // A pattern ending in a dot, "*." the common one, is the names without an extension on Windows: the save and
    // load menus list the save folders (save/savea ...) with it. fnmatch wanted a name ending in a dot, none did,
    // and both menus' lists stayed empty: nothing to pick, the Save button with no slot to write.
    else if (find->pattern.size() > 1 && find->pattern.back() == '.' && find->pattern != "..") {
        while (find->pattern.size() > 1 && find->pattern.back() == '.') {
            find->pattern.pop_back();
        }
        find->noExtension = true;
    }
    find->handle = opendir(find->dir.empty() ? "." : find->dir.c_str());
    if (!find->handle) {
        delete find;
        return nullptr;
    }
    return find;
}

static void CloseFind(DKFind *find) {
    if (find) {
        if (find->handle) {
            closedir(find->handle);
        }
        delete find;
    }
}

static void FillFindData(const std::string &name, const struct stat &st, WIN32_FIND_DATAA *data) {
    memset(data, 0, sizeof(*data));
    data->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    data->nFileSizeLow = (DWORD)st.st_size;
    data->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
    FileTimeFromUnix(st.st_mtime, &data->ftLastWriteTime);
    FileTimeFromUnix(st.st_mtime, &data->ftCreationTime);
    FileTimeFromUnix(st.st_atime, &data->ftLastAccessTime);
    snprintf(data->cFileName, sizeof(data->cFileName), "%s", name.c_str());
}

HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *data) {
    DKFind *find = OpenFind(pattern);
    if (!find) {
        return INVALID_HANDLE_VALUE;
    }
    std::string name;
    struct stat st;
    if (!FindNextEntry(find, name, st)) {
        CloseFind(find);
        return INVALID_HANDLE_VALUE;
    }
    FillFindData(name, st, data);
    return find;
}

BOOL FindNextFileA(HANDLE handle, WIN32_FIND_DATAA *data) {
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    std::string name;
    struct stat st;
    if (!FindNextEntry((DKFind *)handle, name, st)) {
        return FALSE;
    }
    FillFindData(name, st, data);
    return TRUE;
}

BOOL FindClose(HANDLE handle) {
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    CloseFind((DKFind *)handle);
    return TRUE;
}

static void FillFindData(const std::string &name, const struct stat &st, struct _finddata_t *data) {
    memset(data, 0, sizeof(*data));
    data->attrib = S_ISDIR(st.st_mode) ? _A_SUBDIR : _A_NORMAL;
    if (!(st.st_mode & S_IWUSR)) {
        data->attrib |= _A_RDONLY;
    }
    data->time_write = st.st_mtime;
    data->time_access = st.st_atime;
    data->time_create = st.st_mtime;
    data->size = (uint32_t)st.st_size;
    snprintf(data->name, sizeof(data->name), "%s", name.c_str());
}

intptr_t _findfirst(const char *pattern, struct _finddata_t *data) {
    DKFind *find = OpenFind(pattern);
    if (!find) {
        return -1;
    }
    std::string name;
    struct stat st;
    if (!FindNextEntry(find, name, st)) {
        CloseFind(find);
        return -1;
    }
    FillFindData(name, st, data);
    return (intptr_t)find;
}

int _findnext(intptr_t handle, struct _finddata_t *data) {
    if (handle == -1 || handle == 0) {
        return -1;
    }
    std::string name;
    struct stat st;
    if (!FindNextEntry((DKFind *)handle, name, st)) {
        return -1;
    }
    FillFindData(name, st, data);
    return 0;
}

int _findclose(intptr_t handle) {
    if (handle == -1 || handle == 0) {
        return -1;
    }
    CloseFind((DKFind *)handle);
    return 0;
}

/* ---------------------------------------------------------------------------------------------------------------
 * Time
 * ------------------------------------------------------------------------------------------------------------- */
static uint64_t MonotonicNanoseconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

/* The game's clock leaves out the time the app spends in the background. Every absolute time of the game comes from
   here (Sys_Milliseconds: the client's realtime and its packets' times, the netchan, the client's entity
   interpolation, the menus, the sound). With the time away counted, a pause longer than cl_timeout (1000 s) made the
   client drop its connection to the local server and connect again at once (CL_CheckForResend): a long loading
   screen, then the player respawned into the running game - a storm of sounds, the player gliding without
   animations.

   The clock never stands still: after SDL_EVENT_WILL_ENTER_BACKGROUND the game thread runs on until its next event
   pump, where SDL holds it (SDL returns from the pump with the pause once more before blocking), and a stopped clock
   kept it in SDL_main's wait for the next millisecond for good - it never pumped again, never saw the resume, and the
   screen stayed black after a pause. Instead, back in the foreground the clock goes on from the last time it gave
   the game: the time SDL held the game thread is taken out then. */
static std::mutex g_clockMutex;
static bool g_inBackground = false;
static uint64_t g_timeAwayNs = 0;           /* the background time taken out of the clock so far */
static uint64_t g_lastGameNs = 0;           /* the last time given out: never backwards */

static uint64_t GameNanoseconds(void) {
    std::lock_guard<std::mutex> lock(g_clockMutex);
    uint64_t gameNs = MonotonicNanoseconds() - g_timeAwayNs;
    if (gameNs < g_lastGameNs)
        gameNs = g_lastGameNs;
    g_lastGameNs = gameNs;
    return gameNs;
}

void DK_Android_SetInBackground(int inBackground) {
    std::lock_guard<std::mutex> lock(g_clockMutex);
    if (inBackground) {
        g_inBackground = true;
        return;
    }
    if (!g_inBackground)
        return;
    g_inBackground = false;
    const uint64_t now = MonotonicNanoseconds();
    if (now - g_timeAwayNs > g_lastGameNs)
        g_timeAwayNs = now - g_lastGameNs;
}

DWORD timeGetTime(void) {
    return (DWORD)(GameNanoseconds() / 1000000ULL);
}

DWORD GetTickCount(void) {
    return timeGetTime();
}

void Sleep(DWORD milliseconds) {
    struct timespec ts;
    ts.tv_sec = milliseconds / 1000;
    ts.tv_nsec = (long)(milliseconds % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

BOOL QueryPerformanceCounter(LARGE_INTEGER *count) {
    if (!count) {
        return FALSE;
    }
    count->QuadPart = (LONGLONG)MonotonicNanoseconds();
    return TRUE;
}

BOOL QueryPerformanceFrequency(LARGE_INTEGER *frequency) {
    if (!frequency) {
        return FALSE;
    }
    frequency->QuadPart = 1000000000LL;
    return TRUE;
}

static void FillSystemTime(const struct tm &tm, long nanoseconds, SYSTEMTIME *time) {
    time->wYear = (WORD)(tm.tm_year + 1900);
    time->wMonth = (WORD)(tm.tm_mon + 1);
    time->wDayOfWeek = (WORD)tm.tm_wday;
    time->wDay = (WORD)tm.tm_mday;
    time->wHour = (WORD)tm.tm_hour;
    time->wMinute = (WORD)tm.tm_min;
    time->wSecond = (WORD)tm.tm_sec;
    time->wMilliseconds = (WORD)(nanoseconds / 1000000L);
}

void GetLocalTime(SYSTEMTIME *time) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    localtime_r(&ts.tv_sec, &tm);
    FillSystemTime(tm, ts.tv_nsec, time);
}

void GetSystemTime(SYSTEMTIME *time) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    struct tm tm;
    gmtime_r(&ts.tv_sec, &tm);
    FillSystemTime(tm, ts.tv_nsec, time);
}

/* ---------------------------------------------------------------------------------------------------------------
 * Messages
 * ------------------------------------------------------------------------------------------------------------- */
static thread_local DWORD t_lastError = 0;

DWORD GetLastError(void) {
    return t_lastError ? t_lastError : (DWORD)errno;
}

void SetLastError(DWORD error) {
    t_lastError = error;
}

int MessageBoxA(HWND owner, const char *text, const char *caption, UINT type) {
    (void)owner;
    const bool error = (type & 0xF0u) == MB_ICONERROR || (caption && strcasecmp(caption, "Error") == 0);
    __android_log_print(error ? ANDROID_LOG_ERROR : ANDROID_LOG_WARN, DK_LOG_TAG, "%s: %s",
                        caption ? caption : "", text ? text : "");
    // a box stops the game until it is closed: only for the errors that end it
    if (error) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, caption ? caption : "Daikatana", text ? text : "", nullptr);
    }
    return IDOK;
}

void OutputDebugStringA(const char *text) {
    if (text) {
        __android_log_write(ANDROID_LOG_DEBUG, DK_LOG_TAG, text);
    }
}

BOOL MessageBeep(UINT type) {
    (void)type;
    return TRUE;
}

/* ---------------------------------------------------------------------------------------------------------------
 * The game's DLLs
 * ------------------------------------------------------------------------------------------------------------- */
struct DKModule {
    void *handle;
    int references;
    std::string path;     // where the linker found the library (dl_iterate_phdr), to tell its own symbols
};

static std::mutex &g_modulesMutex = *new std::mutex;
static std::vector<DKModule *> &g_modules = *new std::vector<DKModule *>;

// "dlls\\world.dll", "./dlls/physics.dll", "ref_gl.dll" -> "libdk_world.so", "libdk_physics.so", "libdk_ref_gl.so"
static std::string AndroidLibraryName(const char *name) {
    std::string base(name);
    const size_t slash = base.find_last_of("/\\");
    if (slash != std::string::npos) {
        base = base.substr(slash + 1);
    }
    const size_t dot = base.rfind('.');
    if (dot != std::string::npos) {
        base = base.substr(0, dot);
    }
    for (char &c : base) {
        c = (char)tolower((unsigned char)c);
    }
    if (base.compare(0, 3, "lib") == 0) {
        return base + ".so";
    }
    return "libdk_" + base + ".so";
}

struct PathSearch {
    const char *suffix;
    std::string found;
};

static int FindLoadedPath(struct dl_phdr_info *info, size_t size, void *data) {
    (void)size;
    auto *search = (PathSearch *)data;
    if (!info->dlpi_name) {
        return 0;
    }
    const size_t length = strlen(info->dlpi_name);
    const size_t suffixLength = strlen(search->suffix);
    if (length >= suffixLength && strcmp(info->dlpi_name + length - suffixLength, search->suffix) == 0 &&
        (length == suffixLength || info->dlpi_name[length - suffixLength - 1] == '/')) {
        search->found = info->dlpi_name;
        return 1;
    }
    return 0;
}

HMODULE LoadLibraryA(const char *name) {
    if (!name || !*name) {
        return nullptr;
    }
    const std::string library = AndroidLibraryName(name);
    void *handle = dlopen(library.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        __android_log_print(ANDROID_LOG_ERROR, DK_LOG_TAG, "LoadLibrary(%s): %s", name, dlerror());
        SetLastError(ENOENT);
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(g_modulesMutex);
    for (DKModule *module : g_modules) {
        if (module->handle == handle) {
            // dlopen counted one more reference: FreeLibrary drops one, like Windows
            module->references++;
            return module;
        }
    }
    auto *module = new DKModule;
    module->handle = handle;
    module->references = 1;
    PathSearch search{library.c_str(), {}};
    dl_iterate_phdr(FindLoadedPath, &search);
    module->path = search.found;
    g_modules.push_back(module);
    __android_log_print(ANDROID_LOG_INFO, DK_LOG_TAG, "LoadLibrary(%s): %s", name,
                        module->path.empty() ? library.c_str() : module->path.c_str());
    return module;
}

static DKModule *FindModule(HMODULE module) {
    for (DKModule *candidate : g_modules) {
        if (candidate == module) {
            return candidate;
        }
    }
    return nullptr;
}

FARPROC GetProcAddress(HMODULE module, const char *name) {
    if (!module || !name) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_modulesMutex);
    DKModule *dkModule = FindModule(module);
    if (!dkModule) {
        return nullptr;
    }
    void *symbol = dlsym(dkModule->handle, name);
    if (!symbol) {
        return nullptr;
    }
    // dlsym also searches the libraries this one needs (libdk_weapons.so -> libdk_world.so): GetProcAddress
    // only knows the module's own exports
    if (!dkModule->path.empty()) {
        Dl_info info;
        if (dladdr(symbol, &info) && info.dli_fname && strcmp(info.dli_fname, dkModule->path.c_str()) != 0) {
            return nullptr;
        }
    }
    return symbol;
}

BOOL FreeLibrary(HMODULE module) {
    if (!module) {
        return FALSE;
    }
    void *handle;
    {
        std::lock_guard<std::mutex> lock(g_modulesMutex);
        DKModule *dkModule = FindModule(module);
        if (!dkModule) {
            return FALSE;
        }
        handle = dkModule->handle;
        // Windows unloads a DLL with its last FreeLibrary and the next LoadLibrary starts it with fresh globals
        // (physics.dll and the DLLs it loads are unloaded on every "map"): the same here, through dlclose
        if (--dkModule->references == 0) {
            for (size_t i = 0; i < g_modules.size(); i++) {
                if (g_modules[i] == dkModule) {
                    g_modules.erase(g_modules.begin() + (ptrdiff_t)i);
                    break;
                }
            }
            delete dkModule;
        }
    }
    return dlclose(handle) == 0 ? TRUE : FALSE;
}

HMODULE GetModuleHandleA(const char *name) {
    if (!name) {
        return nullptr;
    }
    const std::string library = AndroidLibraryName(name);
    std::lock_guard<std::mutex> lock(g_modulesMutex);
    for (DKModule *module : g_modules) {
        const size_t length = module->path.size();
        if (length >= library.size() &&
            module->path.compare(length - library.size(), library.size(), library) == 0) {
            return module;
        }
    }
    return nullptr;
}

DWORD GetModuleFileNameA(HMODULE module, char *buf, DWORD size) {
    if (!buf || size == 0) {
        return 0;
    }
    std::string path;
    if (module) {
        std::lock_guard<std::mutex> lock(g_modulesMutex);
        DKModule *dkModule = FindModule(module);
        if (dkModule) {
            path = dkModule->path;
        }
    } else {
        char cwd[PATH_MAX];
        if (getcwd(cwd, sizeof(cwd))) {
            path = std::string(cwd) + "/daikatana.exe";
        }
    }
    snprintf(buf, size, "%s", path.c_str());
    return (DWORD)strlen(buf);
}

} // extern "C"
