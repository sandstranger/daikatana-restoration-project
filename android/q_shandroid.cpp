/*
 * q_shandroid.cpp -- base/win32/q_shwin.cpp on Android: hunks, the millisecond clock, directory searches.
 * Built into the game and into the renderer, like q_shwin.cpp (each keeps its own hunk state).
 */
#include <stdint.h>
#include <sys/mman.h>

#include "qcommon.h"

//===============================================================================
// Hunks: VirtualAlloc reserved the whole size and committed it as it was used. An anonymous mapping does the same
// (pages are given and zeroed when first touched). The mapped size is kept in front of the hunk for Hunk_Free.

int hunkcount;

byte *membase;
int hunkmaxsize;
int cursize;

#define HUNK_HEADER 64      // keeps the hunk 64 byte aligned, like the VirtualAlloc'd one (page aligned there)

/* The hunks Hunk_Begin made. Hunk_Free is also given pointers from inside a hunk (Mod_LoadBrushModel frees its fog
 * surfaces' polys, Hunk_Alloc'd): VirtualFree refused those on Windows and nothing happened, here the "size" in
 * front of them was read (out of bounds) and munmap'd from there - a piece of a live hunk unmapped. Only a hunk's
 * own base is unmapped now. The game and the renderer each have their own copy of this file. */
#define MAX_HUNKS 1024
static void *hunk_bases[MAX_HUNKS];
static int hunk_base_count;

static int Hunk_FindBase(void *base)
{
    for (int i = 0; i < hunk_base_count; i++)
    {
        if (hunk_bases[i] == base)
            return i;
    }
    return -1;
}

void *Hunk_Begin(int maxsize)
{
    cursize = 0;
    hunkmaxsize = maxsize;

    const size_t mapped = (size_t)maxsize + HUNK_HEADER;
    void *mapping = mmap(NULL, mapped, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (mapping == MAP_FAILED)
        Sys_Error("Hunk_Begin: unable to reserve %d bytes", maxsize);

    *(size_t *)mapping = mapped;
    membase = (byte *)mapping + HUNK_HEADER;
    if (hunk_base_count < MAX_HUNKS)
        hunk_bases[hunk_base_count++] = membase;
    return membase;
}

void *Hunk_Alloc(int size)
{
    // round to cacheline
    size = (size + 31) & ~31;

    cursize += size;
    if (cursize > hunkmaxsize)
        Sys_Error("Hunk_Alloc overflow");
    return membase + cursize - size;
}

int Hunk_End(void)
{
    hunkcount++;
    return cursize;
}

void Hunk_Free(void *base)
{
    const int index = base ? Hunk_FindBase(base) : -1;

    // not a hunk's base (a piece of a hunk, or a hunk beyond MAX_HUNKS): left alone, as VirtualFree did
    if (index < 0)
        return;
    hunk_bases[index] = hunk_bases[--hunk_base_count];

    byte *mapping = (byte *)base - HUNK_HEADER;
    munmap(mapping, *(size_t *)mapping);
    hunkcount--;
}

//===============================================================================

int curtime;

int Sys_Milliseconds(void)
{
    static int base;
    static qboolean initialized = false;

    if (!initialized)
    {
        // let base retain 16 bits of effectively random data
        base = (int)(timeGetTime() & 0xffff0000u);
        initialized = true;
    }
    curtime = (int)timeGetTime() - base;

    return curtime;
}

void Sys_Mkdir(char *path)
{
    dk_mkdir(path);
}

//============================================
// Directory searches: "dir/*.ext" patterns, the case of the names ignored as on Windows

static char findbase[MAX_OSPATH];
static char findpath[MAX_OSPATH];
static intptr_t findhandle;

static qboolean CompareAttributes(unsigned found, unsigned musthave, unsigned canthave)
{
    if ((found & _A_RDONLY) && (canthave & SFF_RDONLY))
        return false;
    if ((found & _A_HIDDEN) && (canthave & SFF_HIDDEN))
        return false;
    if ((found & _A_SYSTEM) && (canthave & SFF_SYSTEM))
        return false;
    if ((found & _A_SUBDIR) && (canthave & SFF_SUBDIR))
        return false;
    if ((found & _A_ARCH) && (canthave & SFF_ARCH))
        return false;

    if ((musthave & SFF_RDONLY) && !(found & _A_RDONLY))
        return false;
    if ((musthave & SFF_HIDDEN) && !(found & _A_HIDDEN))
        return false;
    if ((musthave & SFF_SYSTEM) && !(found & _A_SYSTEM))
        return false;
    if ((musthave & SFF_SUBDIR) && !(found & _A_SUBDIR))
        return false;
    if ((musthave & SFF_ARCH) && !(found & _A_ARCH))
        return false;

    return true;
}

// "." and ".." are listed by Windows too, the game skips them itself
char *Sys_FindFirst(char *path, unsigned musthave, unsigned canthave)
{
    struct _finddata_t findinfo;

    if (findhandle)
        Sys_Error("Sys_BeginFind without close");
    findhandle = 0;

    COM_FilePath(path, findbase);
    findhandle = _findfirst(path, &findinfo);
    if (findhandle == -1)
        return NULL;
    // Windows' _findfirst gives the first match even when it fails the attributes; the game's loop then asks
    // Sys_FindNext. Keep that: a mismatch ends this call, not the search.
    if (!CompareAttributes(findinfo.attrib, musthave, canthave))
        return NULL;
    Com_sprintf(findpath, sizeof(findpath), "%s/%s", findbase, findinfo.name);
    return findpath;
}

char *Sys_FindNext(unsigned musthave, unsigned canthave)
{
    struct _finddata_t findinfo;

    if (findhandle == -1 || findhandle == 0)
        return NULL;
    if (_findnext(findhandle, &findinfo) == -1)
        return NULL;
    if (!CompareAttributes(findinfo.attrib, musthave, canthave))
        return NULL;
    Com_sprintf(findpath, sizeof(findpath), "%s/%s", findbase, findinfo.name);
    return findpath;
}

void Sys_FindClose(void)
{
    if (findhandle != -1 && findhandle != 0)
        _findclose(findhandle);
    findhandle = 0;
}

void Sys_Delete(char *path)
{
    DeleteFileA(path);
}

// the date and time of a file in the user's format (the savegame menu)
void Sys_DateTime(char *path, char *date, int dateSize, char *time, int timeSize)
{
    char resolved[MAX_OSPATH];
    struct stat st;

    if (stat(dk_resolve_path(path, resolved, sizeof(resolved)), &st) != 0)
    {
        if (date && dateSize)
            *date = 0;
        if (time && timeSize)
            *time = 0;
        return;
    }

    struct tm local;
    const time_t modified = st.st_mtime;
    localtime_r(&modified, &local);

    if (date && dateSize)
        strftime(date, (size_t)dateSize, "%x", &local);
    if (time && timeSize)
        strftime(time, (size_t)timeSize, "%H:%M", &local);
}

// CompareFileTime of the two files' write times: -1, 0, 1 (0 when either is missing)
int Sys_CompareFileDateTime(char *path1, char *path2)
{
    char resolved1[MAX_OSPATH];
    char resolved2[MAX_OSPATH];
    struct stat st1, st2;

    if (!path1 || !path2)
        return 0;
    if (stat(dk_resolve_path(path1, resolved1, sizeof(resolved1)), &st1) != 0)
        return 0;
    if (stat(dk_resolve_path(path2, resolved2, sizeof(resolved2)), &st2) != 0)
        return 0;

    if (st1.st_mtim.tv_sec != st2.st_mtim.tv_sec)
        return st1.st_mtim.tv_sec < st2.st_mtim.tv_sec ? -1 : 1;
    if (st1.st_mtim.tv_nsec != st2.st_mtim.tv_nsec)
        return st1.st_mtim.tv_nsec < st2.st_mtim.tv_nsec ? -1 : 1;
    return 0;
}
