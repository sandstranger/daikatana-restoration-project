/*
 * dk_android_compat.h -- the Win32/MSVC surface the Daikatana sources expect, on Android.
 *
 * Force-included (-include) into every Daikatana translation unit of the Android build, and included by the
 * windows.h/io.h/direct.h/... stand-ins in android/include. Types keep their Win32 widths (DWORD and LONG are
 * 32 bit on LP64 too: they end up in file and network structures). The functions that need code live in
 * libdk_platform.so (android/dk_platform.cpp), shared by the game and all its "DLLs".
 *
 * The same layer builds the game on Linux (android/host: DK_HOST_BUILD) to run it under ASan and UBSan.
 * DK_POSIX_PORT marks what belongs to this layer, on both; __ANDROID__ what is Android's alone (the launcher's
 * settings, GLES contexts, ANGLE, Swappy, the activity's lifecycle).
 */
#ifndef DK_ANDROID_COMPAT_H
#define DK_ANDROID_COMPAT_H

#if !defined(__ANDROID__) && !defined(DK_HOST_BUILD)
#error "dk_android_compat.h is for the Android build (and its Linux host build) only"
#endif

#define DK_POSIX_PORT 1

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <errno.h>
#include <stdarg.h>
#include <math.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#if defined(DK_HOST_BUILD) && defined(__cplusplus)
/* The Linux host build uses GCC's libstdc++ (the NDK's libc++ pushes away the min/max macros of the windows.h
 * stand-in around its own headers, libstdc++ does not): its headers come first, before those macros exist. */
#include <algorithm>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
#endif

#ifdef __cplusplus
#define DK_EXTERN_C extern "C"
#define DK_EXTERN_C_BEGIN extern "C" {
#define DK_EXTERN_C_END }
#else
#define DK_EXTERN_C extern
#define DK_EXTERN_C_BEGIN
#define DK_EXTERN_C_END
#endif

#define DK_PLATFORM_API __attribute__((visibility("default")))

/* ---------------------------------------------------------------------------------------------------------------
 * MSVC keywords and calling conventions
 * ------------------------------------------------------------------------------------------------------------- */
#define __cdecl
#define __stdcall
#define __fastcall
#define _cdecl
#define _stdcall
#define __forceinline inline __attribute__((always_inline))
#define WINAPI
#define WINAPIV
#define APIENTRY
#define CALLBACK
#define PASCAL
#define CONST const

/* __declspec(x): dllexport makes a symbol visible to dlsym (GetProcAddress), the rest is dropped or mapped. */
#define __declspec(x) DK_DECLSPEC_##x
#define DK_DECLSPEC_dllexport __attribute__((visibility("default")))
#define DK_DECLSPEC_dllimport
#define DK_DECLSPEC_noreturn __attribute__((noreturn))
#define DK_DECLSPEC_naked
#define DK_DECLSPEC_thread __thread
#define DK_DECLSPEC_novtable
#define DK_DECLSPEC_selectany __attribute__((weak))
#define DK_DECLSPEC_noinline __attribute__((noinline))
#define DK_DECLSPEC_align(n) __attribute__((aligned(n)))
#define DK_DECLSPEC_deprecated

#define __int8 char
#define __int16 short
#define __int32 int
#define __int64 long long

/* ---------------------------------------------------------------------------------------------------------------
 * Win32 types (Win32/Win64 widths: LONG and DWORD stay 32 bit)
 * ------------------------------------------------------------------------------------------------------------- */
typedef int BOOL;
typedef unsigned char BYTE;
typedef unsigned char UCHAR;
typedef unsigned short WORD;
typedef unsigned short USHORT;
typedef uint32_t DWORD;
typedef uint32_t UINT32;
typedef int32_t INT32;
typedef int32_t LONG;
typedef uint32_t ULONG;
typedef unsigned int UINT;
typedef int INT;
typedef short SHORT;
typedef char CHAR;
typedef char TCHAR;
typedef float FLOAT;
typedef int64_t LONGLONG;
typedef uint64_t ULONGLONG;
typedef int64_t __time64_t;
typedef uintptr_t UINT_PTR;
typedef intptr_t INT_PTR;
typedef uintptr_t ULONG_PTR;
typedef intptr_t LONG_PTR;
typedef uintptr_t DWORD_PTR;
typedef uintptr_t WPARAM;
typedef intptr_t LPARAM;
typedef intptr_t LRESULT;
typedef DWORD COLORREF;
typedef int HRESULT;
typedef void VOID;
typedef void *PVOID;
typedef void *LPVOID;
typedef const void *LPCVOID;
typedef char *LPSTR;
typedef char *PSTR;
typedef const char *LPCSTR;
typedef const char *PCSTR;
typedef char *LPTSTR;
typedef const char *LPCTSTR;
typedef DWORD *LPDWORD;
typedef DWORD *PDWORD;
typedef BYTE *LPBYTE;
typedef BYTE *PBYTE;
typedef BOOL *LPBOOL;
typedef LONG *PLONG;
typedef LONG *LPLONG;
typedef WORD *LPWORD;
typedef void *HANDLE;
typedef void *HINSTANCE;
typedef void *HMODULE;
typedef void *HWND;
typedef void *HDC;
typedef void *HGLRC;
typedef void *HKEY;
typedef void *HMENU;
typedef void *HICON;
typedef void *HCURSOR;
typedef void *HBRUSH;
typedef void *HBITMAP;
typedef void *HPALETTE;
typedef void *HGDIOBJ;
typedef void *HFONT;
typedef void *HGLOBAL;
typedef void *HLOCAL;
typedef void *HRGN;
typedef void *HMONITOR;
typedef void *FARPROC;
typedef void *PROC;
typedef HANDLE *PHANDLE;
typedef HANDLE *LPHANDLE;

typedef struct tagRECT { LONG left, top, right, bottom; } RECT, *PRECT, *LPRECT;
typedef struct tagPOINT { LONG x, y; } POINT, *PPOINT, *LPPOINT;
typedef struct tagSIZE { LONG cx, cy; } SIZE, *PSIZE, *LPSIZE;
typedef struct _FILETIME { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *PFILETIME, *LPFILETIME;
typedef struct _SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;
typedef union _LARGE_INTEGER {
    struct { DWORD LowPart; LONG HighPart; };
    struct { DWORD LowPart; LONG HighPart; } u;
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;
typedef struct _SECURITY_ATTRIBUTES { DWORD nLength; LPVOID lpSecurityDescriptor; BOOL bInheritHandle; }
    SECURITY_ATTRIBUTES, *PSECURITY_ATTRIBUTES, *LPSECURITY_ATTRIBUTES;
typedef struct tagMSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG;
typedef struct tagPALETTEENTRY { BYTE peRed, peGreen, peBlue, peFlags; } PALETTEENTRY;
typedef struct tagRGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;

#ifndef MAX_PATH
#define MAX_PATH 260
#endif
#ifndef _MAX_PATH
#define _MAX_PATH 260
#endif
#ifndef _MAX_DRIVE
#define _MAX_DRIVE 3
#endif
#ifndef _MAX_DIR
#define _MAX_DIR 256
#endif
#ifndef _MAX_FNAME
#define _MAX_FNAME 256
#endif
#ifndef _MAX_EXT
#define _MAX_EXT 256
#endif

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif
#ifndef CONST
#define CONST const
#endif

#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define INFINITE 0xFFFFFFFFu
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define S_OK ((HRESULT)0)
#define E_FAIL ((HRESULT)0x80004005)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define ERROR_SUCCESS 0L
#define ERROR_ALREADY_EXISTS 183L

#define MB_OK 0x00000000u
#define MB_OKCANCEL 0x00000001u
#define MB_YESNO 0x00000004u
#define MB_ICONHAND 0x00000010u
#define MB_ICONERROR 0x00000010u
#define MB_ICONSTOP 0x00000010u
#define MB_ICONQUESTION 0x00000020u
#define MB_ICONEXCLAMATION 0x00000030u
#define MB_ICONWARNING 0x00000030u
#define MB_ICONINFORMATION 0x00000040u
#define MB_ICONASTERISK 0x00000040u
#define MB_SYSTEMMODAL 0x00001000u
#define MB_TASKMODAL 0x00002000u
#define MB_SETFOREGROUND 0x00010000u
#define MB_TOPMOST 0x00040000u
#define IDOK 1
#define IDCANCEL 2
#define IDYES 6
#define IDNO 7

#define FILE_ATTRIBUTE_READONLY 0x00000001u
#define FILE_ATTRIBUTE_HIDDEN 0x00000002u
#define FILE_ATTRIBUTE_SYSTEM 0x00000004u
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010u
#define FILE_ATTRIBUTE_ARCHIVE 0x00000020u
#define FILE_ATTRIBUTE_NORMAL 0x00000080u
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)

#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_SUBDIR 0x10
#define _A_ARCH 0x20

#define LOWORD(l) ((WORD)(((DWORD_PTR)(l)) & 0xffff))
#define HIWORD(l) ((WORD)((((DWORD_PTR)(l)) >> 16) & 0xffff))
#define LOBYTE(w) ((BYTE)(((DWORD_PTR)(w)) & 0xff))
#define HIBYTE(w) ((BYTE)((((DWORD_PTR)(w)) >> 8) & 0xff))
#define MAKEWORD(a, b) ((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))
#define MAKELONG(a, b) ((LONG)(((WORD)(a)) | ((DWORD)((WORD)(b))) << 16))
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r) | ((WORD)((BYTE)(g)) << 8)) | (((DWORD)(BYTE)(b)) << 16)))
#define __TEXT(x) x
#define TEXT(x) x
#define _T(x) x

#define ZeroMemory(dst, len) memset((dst), 0, (len))
#define FillMemory(dst, len, fill) memset((dst), (fill), (len))
#define CopyMemory(dst, src, len) memcpy((dst), (src), (len))
#define MoveMemory(dst, src, len) memmove((dst), (src), (len))

#define UNREFERENCED_PARAMETER(p) ((void)(p))
#define _ASSERTE(expr) ((void)0)
#define _ASSERT(expr) ((void)0)
#define _RPT0(a, b) ((void)0)
#define _RPT1(a, b, c) ((void)0)
#define _RPT2(a, b, c, d) ((void)0)
#define _CrtSetDbgFlag(f) 0
#define _CrtCheckMemory() 1
#define _CrtDumpMemoryLeaks() 0
#define _CRTDBG_ALLOC_MEM_DF 0x01
#define _CRTDBG_LEAK_CHECK_DF 0x20
#define _CRTDBG_REPORT_FLAG (-1)
#define _CRTDBG_CHECK_ALWAYS_DF 0x04
#define DebugBreak() ((void)0)

/* ---------------------------------------------------------------------------------------------------------------
 * C runtime names of MSVC
 * ------------------------------------------------------------------------------------------------------------- */
#ifndef stricmp
#define stricmp strcasecmp
#endif
#ifndef strnicmp
#define strnicmp strncasecmp
#endif
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define strcmpi strcasecmp
#define _strcmpi strcasecmp
#define _mbsicmp strcasecmp
#define _memicmp dk_memicmp
#define memicmp dk_memicmp
#define _strdup strdup
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _snprintf_s(buf, size, count, ...) snprintf((buf), (size), __VA_ARGS__)
#define _strlwr dk_strlwr
#define strlwr dk_strlwr
#define _strupr dk_strupr
#define strupr dk_strupr
#define _strrev dk_strrev
#define strrev dk_strrev
#define itoa dk_itoa
#define _itoa dk_itoa
#define ltoa dk_ltoa
#define _ltoa dk_ltoa
#define _ultoa dk_ultoa
#define _atoi64 atoll
#define _isnan isnan
#define _finite isfinite
#define _copysign copysign
#define _hypot hypot
#define _fileno fileno
#define _unlink unlink
#define _close close
#define _read read
#define _write write
#define _lseek lseek
#define _open open
#define _fdopen fdopen
#define _getcwd getcwd
#define _chdir chdir
#define _rmdir rmdir
#define _access dk_access
#define _mkdir(path) dk_mkdir(path)
#define _stat stat
#define _fstat fstat
#define _strtoui64 strtoull
#define _alloca alloca
#define _getch getchar
#define _kbhit() 0
#define _flushall() fflush(NULL)
#define _O_RDONLY O_RDONLY
#define _O_BINARY 0
#define O_BINARY 0
#define _O_TEXT 0
#define _MAX_DIR_ _MAX_DIR

DK_EXTERN_C_BEGIN

/* the case-insensitive Windows file system: a path is looked up component by component, ignoring case,
 * when it does not exist as given ('\' is a separator too). Returns path, or into buf the path that exists. */
DK_PLATFORM_API const char *dk_resolve_path(const char *path, char *buf, size_t bufSize);
DK_PLATFORM_API FILE *dk_fopen(const char *path, const char *mode);
DK_PLATFORM_API int dk_access(const char *path, int mode);
DK_PLATFORM_API int dk_mkdir(const char *path);
DK_PLATFORM_API int dk_memicmp(const void *a, const void *b, size_t count);

DK_PLATFORM_API char *dk_strlwr(char *s);
DK_PLATFORM_API char *dk_strupr(char *s);
DK_PLATFORM_API char *dk_strrev(char *s);
DK_PLATFORM_API char *dk_itoa(int value, char *buf, int radix);
DK_PLATFORM_API char *dk_ltoa(long value, char *buf, int radix);
DK_PLATFORM_API char *dk_ultoa(unsigned long value, char *buf, int radix);
DK_PLATFORM_API void _splitpath(const char *path, char *drive, char *dir, char *fname, char *ext);
DK_PLATFORM_API void _makepath(char *path, const char *drive, const char *dir, const char *fname, const char *ext);

/* Every fopen of the game goes through the case-insensitive lookup ('\' separators included): the data of the
 * Windows release has mixed case names that the code spells its own way. */
#ifndef DK_PLATFORM_IMPLEMENTATION
#define fopen dk_fopen
#endif

/* time */
DK_PLATFORM_API DWORD timeGetTime(void);
DK_PLATFORM_API DWORD GetTickCount(void);
DK_PLATFORM_API void Sleep(DWORD milliseconds);
DK_PLATFORM_API BOOL QueryPerformanceCounter(LARGE_INTEGER *count);
DK_PLATFORM_API BOOL QueryPerformanceFrequency(LARGE_INTEGER *frequency);
DK_PLATFORM_API void GetLocalTime(SYSTEMTIME *time);
DK_PLATFORM_API void GetSystemTime(SYSTEMTIME *time);
#define timeBeginPeriod(x) 0
#define timeEndPeriod(x) 0

/* messages: logcat, the box itself only for errors (SDL) */
DK_PLATFORM_API int MessageBoxA(HWND owner, const char *text, const char *caption, UINT type);
DK_PLATFORM_API void OutputDebugStringA(const char *text);
DK_PLATFORM_API BOOL MessageBeep(UINT type);
#define MessageBox MessageBoxA
#define OutputDebugString OutputDebugStringA
DK_PLATFORM_API DWORD GetLastError(void);
DK_PLATFORM_API void SetLastError(DWORD error);

/* the game's "DLLs": "dlls\\world.dll", "ref_gl.dll", "audio.dll" are libdk_world.so, libdk_ref_gl.so,
 * libdk_audio.so in the APK's native library folder. GetProcAddress finds only the library's own symbols
 * (dlsym also searches what a library depends on: weapons.so would answer for world.so). */
DK_PLATFORM_API HMODULE LoadLibraryA(const char *name);
DK_PLATFORM_API FARPROC GetProcAddress(HMODULE module, const char *name);
DK_PLATFORM_API BOOL FreeLibrary(HMODULE module);
DK_PLATFORM_API HMODULE GetModuleHandleA(const char *name);
DK_PLATFORM_API DWORD GetModuleFileNameA(HMODULE module, char *buf, DWORD size);
#define LoadLibrary LoadLibraryA
#define GetModuleHandle GetModuleHandleA
#define GetModuleFileName GetModuleFileNameA

/* files */
DK_PLATFORM_API DWORD GetFileAttributesA(const char *path);
DK_PLATFORM_API BOOL CopyFileA(const char *from, const char *to, BOOL failIfExists);
DK_PLATFORM_API BOOL DeleteFileA(const char *path);
DK_PLATFORM_API BOOL CreateDirectoryA(const char *path, void *security);
DK_PLATFORM_API DWORD GetCurrentDirectoryA(DWORD size, char *buf);
#define GetFileAttributes GetFileAttributesA
#define CopyFile CopyFileA
#define DeleteFile DeleteFileA
#define CreateDirectory CreateDirectoryA
#define GetCurrentDirectory GetCurrentDirectoryA

/* FindFirstFile/_findfirst over a "dir\\*.ext" pattern (case-insensitive) */
typedef struct _WIN32_FIND_DATAA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
    DWORD dwReserved0;
    DWORD dwReserved1;
    char cFileName[MAX_PATH];
    char cAlternateFileName[14];
} WIN32_FIND_DATAA, WIN32_FIND_DATA, *LPWIN32_FIND_DATAA, *LPWIN32_FIND_DATA;
DK_PLATFORM_API HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *data);
DK_PLATFORM_API BOOL FindNextFileA(HANDLE find, WIN32_FIND_DATAA *data);
DK_PLATFORM_API BOOL FindClose(HANDLE find);
#define FindFirstFile FindFirstFileA
#define FindNextFile FindNextFileA

struct _finddata_t {
    unsigned attrib;
    int64_t time_create;
    int64_t time_access;
    int64_t time_write;
    uint32_t size;
    char name[MAX_PATH];
};
DK_PLATFORM_API intptr_t _findfirst(const char *pattern, struct _finddata_t *data);
DK_PLATFORM_API int _findnext(intptr_t handle, struct _finddata_t *data);
DK_PLATFORM_API int _findclose(intptr_t handle);

/* threads / sync used by the tools paths (a counter at most) */
#define InterlockedIncrement(p) __sync_add_and_fetch((p), 1)
#define InterlockedDecrement(p) __sync_sub_and_fetch((p), 1)
#define InterlockedExchange(p, v) __sync_lock_test_and_set((p), (v))

/* Named file mappings: the Win32 tools (debug window, path table builder) share memory with the game through
 * them. No such process on Android: opening or creating one fails, as on Windows without the tool. */
#define FILE_MAP_COPY 0x0001
#define FILE_MAP_WRITE 0x0002
#define FILE_MAP_READ 0x0004
#define FILE_MAP_ALL_ACCESS 0x000F001F
#define PAGE_NOACCESS 0x01
#define PAGE_READONLY 0x02
#define PAGE_READWRITE 0x04
static inline HANDLE OpenFileMappingA(DWORD access, BOOL inherit, const char *name)
{ (void)access; (void)inherit; (void)name; return NULL; }
static inline HANDLE CreateFileMappingA(HANDLE file, void *security, DWORD protect, DWORD sizeHigh, DWORD sizeLow,
                                        const char *name)
{ (void)file; (void)security; (void)protect; (void)sizeHigh; (void)sizeLow; (void)name; return NULL; }
static inline LPVOID MapViewOfFile(HANDLE mapping, DWORD access, DWORD offsetHigh, DWORD offsetLow, size_t size)
{ (void)mapping; (void)access; (void)offsetHigh; (void)offsetLow; (void)size; return NULL; }
static inline BOOL UnmapViewOfFile(LPCVOID view) { (void)view; return TRUE; }
static inline BOOL CloseHandle(HANDLE handle) { (void)handle; return TRUE; }
#define OpenFileMapping OpenFileMappingA
#define CreateFileMapping CreateFileMappingA

/* The registry: no keys, as on a machine where Daikatana was never installed (FS_IsFullInstall: full install) */
#define HKEY_CLASSES_ROOT ((HKEY)(uintptr_t)0x80000000)
#define HKEY_CURRENT_USER ((HKEY)(uintptr_t)0x80000001)
#define HKEY_LOCAL_MACHINE ((HKEY)(uintptr_t)0x80000002)
#define KEY_READ 0x20019
#define KEY_WRITE 0x20006
#define KEY_ALL_ACCESS 0xF003F
#define REG_SZ 1
#define REG_DWORD 4
#define ERROR_FILE_NOT_FOUND 2L
static inline LONG RegOpenKeyExA(HKEY key, const char *subKey, DWORD options, DWORD access, HKEY *result)
{ (void)key; (void)subKey; (void)options; (void)access; if (result) *result = NULL; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegQueryValueExA(HKEY key, const char *name, DWORD *reserved, DWORD *type, BYTE *data, DWORD *size)
{ (void)key; (void)name; (void)reserved; (void)type; (void)data; (void)size; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegSetValueExA(HKEY key, const char *name, DWORD reserved, DWORD type, const BYTE *data, DWORD size)
{ (void)key; (void)name; (void)reserved; (void)type; (void)data; (void)size; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegCreateKeyExA(HKEY key, const char *subKey, DWORD reserved, char *cls, DWORD options, DWORD access,
                                   void *security, HKEY *result, DWORD *disposition)
{ (void)key; (void)subKey; (void)reserved; (void)cls; (void)options; (void)access; (void)security; (void)disposition;
  if (result) *result = NULL; return ERROR_FILE_NOT_FOUND; }
static inline LONG RegCloseKey(HKEY key) { (void)key; return ERROR_SUCCESS; }
#define RegOpenKeyEx RegOpenKeyExA
#define RegQueryValueEx RegQueryValueExA
#define RegSetValueEx RegSetValueExA
#define RegCreateKeyEx RegCreateKeyExA

/* drives: no CD-ROM to search for the game data */
#define DRIVE_UNKNOWN 0
#define DRIVE_NO_ROOT_DIR 1
#define DRIVE_REMOVABLE 2
#define DRIVE_FIXED 3
#define DRIVE_REMOTE 4
#define DRIVE_CDROM 5
#define DRIVE_RAMDISK 6
static inline UINT GetDriveTypeA(const char *root) { (void)root; return DRIVE_NO_ROOT_DIR; }
#define GetDriveType GetDriveTypeA
#define SEM_FAILCRITICALERRORS 0x0001
static inline UINT SetErrorMode(UINT mode) { (void)mode; return 0; }

#ifdef __cplusplus
/* the callers pass an unsigned long (DWORD on Windows) */
} extern "C++" { template <typename SizeT> static inline BOOL GetUserNameA(char *buffer, SizeT *size)
#else
static inline BOOL GetUserNameA(char *buffer, DWORD *size)
#endif
{
    static const char name[] = "Player";
    if (!buffer || !size || *size < sizeof(name)) { if (size) *size = (unsigned)sizeof(name); return FALSE; }
    memcpy(buffer, name, sizeof(name));
    *size = (unsigned)sizeof(name);
    return TRUE;
}
#ifdef __cplusplus
} extern "C" {
#endif
#define GetUserName GetUserNameA

static inline long filelength(int fd)
{
    struct stat st;
    return fstat(fd, &st) == 0 ? (long)st.st_size : -1L;
}
#define _filelength filelength

#define _CRT_WARN 0
#define _CRT_ERROR 1
#define _CRT_ASSERT 2
#define _RPTF0(type, msg) ((void)0)
#define _RPTF1(type, msg, a) ((void)0)
#define _RPTF2(type, msg, a, b) ((void)0)
#define _RPT3(type, msg, a, b, c) ((void)0)

/* The Android settings the launcher passes before the game starts (JNA), shared by the game and its renderer */
DK_PLATFORM_API int DK_Android_UseGLES2(void);
DK_PLATFORM_API int DK_Android_OnScreenControlsEnabled(void);
/* the launcher's frame pacing target, frames a second (setTargetFPS) */
DK_PLATFORM_API int DK_Android_TargetFps(void);
DK_PLATFORM_API const char *DK_Android_GetGameDataPath(void);
DK_PLATFORM_API const char *DK_Android_GetControllerDBPath(void);

/* The app going to the background and back (sys_android's lifecycle watch): back in the foreground the clock of
   timeGetTime / GetTickCount goes on from the last time it gave, so the time away is no game time anywhere */
DK_PLATFORM_API void DK_Android_SetInBackground(int inBackground);

DK_EXTERN_C_END

#endif /* DK_ANDROID_COMPAT_H */
