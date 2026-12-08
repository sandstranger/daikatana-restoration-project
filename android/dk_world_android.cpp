/*
 * dk_world_android.cpp -- world.dll pieces that are Win32 debugging tools (DUMPSTAK.CPP: a symbolized stack
 * copied to the clipboard through dbghelp). On Android the "dump_stack" console command only says so; a native
 * crash gets its stack in the tombstone (adb logcat -b crash).
 */
#include <windows.h>
#include <android/log.h>
#include "dumpstak.h"

void DumpStack(DWORD dwFlags)
{
    (void)dwFlags;
    __android_log_write(ANDROID_LOG_INFO, "Daikatana", "dump_stack: not available on Android");
}
