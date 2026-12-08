/* dsound.h on Android: winquake.h only declares DirectSound pointers that nothing uses there */
#pragma once
#include "dk_android_compat.h"
typedef void *LPDIRECTSOUND;
typedef void *LPDIRECTSOUNDBUFFER;
