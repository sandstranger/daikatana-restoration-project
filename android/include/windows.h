/* windows.h on Android: the Win32 subset of dk_android_compat.h, plus what windows.h itself adds. */
#ifndef DK_ANDROID_WINDOWS_H
#define DK_ANDROID_WINDOWS_H
#include "dk_android_compat.h"
#include <fcntl.h>

#ifndef FAR
#define FAR
#endif
#ifndef NEAR
#define NEAR
#endif

/* like windef.h, also in C++ (libc++ pushes and undefines them around its own headers) */
#if !defined(NOMINMAX)
#ifndef min
#define min(a, b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef max
#define max(a, b) (((a) > (b)) ? (a) : (b))
#endif
#endif

#endif
