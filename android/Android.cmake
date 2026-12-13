# -----------------------------------------------------------------------------
# Daikatana on Android (armeabi-v7a, arm64-v8a, x86_64)
#
# Included by the top-level CMakeLists.txt after the legacy DSP source lists are
# collected. Every Win32 DLL stays a library of its own, loaded the same way
# (LoadLibrary/GetProcAddress -> dlopen/dlsym, android/dk_platform.cpp):
#
#   libdaikatana.so     the game (daikatana.exe), SDL_main
#   libdk_physics.so    physics.dll, loads the three below
#   libdk_world.so      world.dll
#   libdk_weapons.so    weapons.dll (links world like weapons.dll links world.lib)
#   libdk_ref_gl.so     ref_gl.dll: the fixed-function GL renderer, GL 2.1 through
#                       glad on gl4es (GLES 2.0) or NG-GL4ES (GLES 3.x), ANGLE optional
#   libdk_audio.so      audio.dll: the SDL3 audio engine
#   libdk_platform.so   the Win32 surface and the launcher's settings, one copy
#                       shared by all of the above
#
# Expected from the app's CMakeLists: SDL3_INCLUDE_DIR, SDL3_LIBRARY and the
# AndroidGraphicsLayer target (Swappy frame pacing, ANGLE shader cache).
#
# DK_HOST_BUILD: the same libraries for Linux x86_64, from android/host (its
# CMakeLists sets the above), to run the game under ASan and UBSan.
# -----------------------------------------------------------------------------

set(DK_ANDROID "${DK_ROOT}/android")

set(DK_ANDROID_COMMON_DEFINITIONS TONGUE_ENGLISH C_ONLY _REENTRANT)
if(DK_HOST_BUILD)
    list(APPEND DK_ANDROID_COMMON_DEFINITIONS DK_HOST_BUILD)
    # android/log.h to stderr
    set(DK_ANDROID_HOST_INCLUDE "${DK_ANDROID}/host/include")
    set(DK_ANDROID_LOG_LIB "")
else()
    set(DK_ANDROID_HOST_INCLUDE "")
    set(DK_ANDROID_LOG_LIB log)
endif()

# Only the libraries that Daikatana defines stay visible to dlsym: the game's DLL
# entry points are DllExport (default visibility through __declspec, see
# dk_android_compat.h) or listed in the per-library version scripts.
set(DK_ANDROID_COMMON_OPTIONS
    -include "${DK_ANDROID}/include/dk_android_compat.h"
    -fno-strict-aliasing
    -fwrapv
    -fsigned-char
    -fno-delete-null-pointer-checks
    # MSVC 6 C++: a function passed where a void * is expected (RegisterFunc and the save tables), ...
    -fms-extensions
    -fms-compatibility
    # ... and the keywords of a current MSVC (char16_t/char32_t for libc++). _MSC_VER stays undefined on
    # Android: the sources take their non-Windows branches.
    -fms-compatibility-version=19.40
    -w
)

function(dk_android_target TARGET)
    target_include_directories(${TARGET} BEFORE PRIVATE "${DK_ANDROID}/include" "${DK_ANDROID}/glad"
        ${DK_ANDROID_HOST_INCLUDE})
    target_include_directories(${TARGET} PRIVATE ${SDL3_INCLUDE_DIR})
    target_compile_definitions(${TARGET} PRIVATE ${DK_ANDROID_COMMON_DEFINITIONS})
    target_compile_options(${TARGET} PRIVATE ${DK_ANDROID_COMMON_OPTIONS})
    set_target_properties(${TARGET} PROPERTIES
        C_STANDARD 11
        C_EXTENSIONS ON
        CXX_STANDARD 17
        CXX_EXTENSIONS ON
        POSITION_INDEPENDENT_CODE ON
    )
endfunction()

function(dk_android_library TARGET DSP_FILE)
    dk_configure_target(${TARGET} "${DSP_FILE}")
    dk_android_target(${TARGET})
    # A DLL's calls into itself stay in itself, as on Windows. The game, physics, world, weapons, audio and the
    # renderer each carry their own Com_Printf, Com_sprintf, IonCommon, ...: JNA opens libdaikatana.so with
    # RTLD_GLOBAL, so without this its definitions would take over every DLL loaded after it.
    target_link_options(${TARGET} PRIVATE "-Wl,-Bsymbolic")
    # dk_so.h: the DLL interface header of the non-Windows builds (world.cpp, weapons' main.cpp, com_main.cpp)
    target_include_directories(${TARGET} AFTER PRIVATE "${DK_BASE}/linux")
    target_link_libraries(${TARGET} PRIVATE dk_platform ${SDL3_LIBRARY} ${DK_ANDROID_LOG_LIB} dl m)
endfunction()

# --- libdk_platform.so --------------------------------------------------------
add_library(dk_platform SHARED
    "${DK_ANDROID}/dk_platform.cpp"
    "${DK_ANDROID}/dk_sdlnet.cpp"
)
dk_android_target(dk_platform)
# The compat header is force-included (-include) before the first line of these files: a #define there came too
# late, fopen stayed dk_fopen inside dk_fopen itself (endless recursion, a crash at the first file the game opened).
target_compile_definitions(dk_platform PRIVATE DK_PLATFORM_IMPLEMENTATION)
target_link_libraries(dk_platform PRIVATE ${SDL3_LIBRARY} ${DK_ANDROID_LOG_LIB} dl)

# --- sources ------------------------------------------------------------------
# IonCommon: the inter-process path table sync (named file mappings of the Win32
# tools) has an Android stand-in that does nothing.
list(FILTER IONCOMMON_SRC EXCLUDE REGEX "/user/(dk_thread|Swmrg)\\.cpp$")
list(APPEND IONCOMMON_SRC "${DK_ANDROID}/dk_thread_android.cpp")

# The game: the Win32 system layer is replaced, the SDL3 input/network stay.
list(FILTER DAIKATANA_SRC EXCLUDE REGEX "/base/win32/(cd_win|conproc|q_shwin|sys_win|net_wins|in_win)\\.cpp$")
list(FILTER DAIKATANA_SRC EXCLUDE REGEX "/linux/")
# mp_launch.cpp starts the mplayer.com client / a browser through CreateProcess: sys_android.cpp has both
list(FILTER DAIKATANA_SRC EXCLUDE REGEX "/base/dk_/mp_launch\.cpp$")
list(APPEND DAIKATANA_SRC
    "${DK_ROOT}/base/win32/cdaudio_stub.cpp"
    "${DK_ANDROID}/sys_android.cpp"
    "${DK_ANDROID}/q_shandroid.cpp"
)
list(REMOVE_DUPLICATES DAIKATANA_SRC)

# world: DUMPSTAK.CPP symbolizes the stack through dbghelp.dll
list(FILTER WORLD_SRC EXCLUDE REGEX "/dlls/world/DUMPSTAK\.CPP$")
list(APPEND WORLD_SRC "${DK_ANDROID}/dk_world_android.cpp")

list(FILTER REF_GL_SRC EXCLUDE REGEX "/base/win32/q_shwin\\.cpp$")
list(APPEND REF_GL_SRC
    "${DK_ROOT}/base/ref_gl/gl_astc.cpp"
    "${DK_ANDROID}/q_shandroid.cpp"
    "${DK_ANDROID}/dk_glu.cpp"
    "${DK_ANDROID}/dk_glad_procs.cpp"
    "${DK_ANDROID}/glad/glad.c"
)
list(REMOVE_DUPLICATES REF_GL_SRC)

# --- static parts ---------------------------------------------------------------
add_library(IonCommon STATIC ${IONCOMMON_SRC})
dk_configure_target(IonCommon "${DK_ROOT}/IonCommon/IonCommon.dsp")
dk_android_target(IonCommon)

if(DK_ENABLE_NEURAL_AI)
    add_library(dk_neural_ai STATIC
        "${DK_ROOT}/base/dk_neural_ai.cpp"
    )
    target_include_directories(dk_neural_ai PRIVATE "${DK_ROOT}" "${DK_BASE}" "${DK_USER}" "${DK_QCOMMON}")
    dk_android_target(dk_neural_ai)
endif()

# --- the DLLs ---------------------------------------------------------------------
add_library(dk_physics SHARED ${PHYSICS_SRC})
dk_android_library(dk_physics "${DK_ROOT}/base/physics/physics.dsp")
target_link_libraries(dk_physics PRIVATE IonCommon)

add_library(dk_world SHARED ${WORLD_SRC})
dk_android_library(dk_world "${DK_ROOT}/dlls/world/world.dsp")
target_link_libraries(dk_world PRIVATE IonCommon)

add_library(dk_weapons SHARED ${WEAPONS_SRC})
dk_android_library(dk_weapons "${DK_ROOT}/dlls/weapons/Weapons.dsp")
# its own IonCommon first: weapons.dll got only world's exports from world.lib
target_link_libraries(dk_weapons PRIVATE IonCommon dk_world)

# gce.dll (the cinematic editor) is not built: the retail game never shipped it, physics loads world and
# weapons only (base/physics/dk_dll.cpp).

add_library(dk_ref_gl SHARED ${REF_GL_SRC})
dk_android_library(dk_ref_gl "${DK_ROOT}/base/ref_gl/ref_gl.dsp")
target_link_libraries(dk_ref_gl PRIVATE IonCommon AndroidGraphicsLayer)

# --- ASTC textures on the OpenGL ES 3.2 path (gl_astc.cpp, dk_astc.cpp) --------
# The app's astc-encoder (app/src/main/jni/astcencsources), its worker threads and the texture cache's writer thread
# live in libdk_platform.so, which stays loaded: vid_restart unloads libdk_ref_gl.so (dlclose), which only uploads.
# Not in the host build (no SDL_GetAndroidCachePath there).
if(NOT DK_HOST_BUILD)
    if(NOT TARGET astctex)
        message(FATAL_ERROR "Daikatana: the astctex target (app/src/main/jni/astcencsources) is missing")
    endif()
    target_sources(dk_platform PRIVATE "${DK_ANDROID}/dk_astc.cpp" "${DK_ANDROID}/dk_astc_cache.cpp")
    target_compile_definitions(dk_platform PRIVATE DK_ASTC=1)
    target_link_libraries(dk_platform PRIVATE astctex)
    target_compile_definitions(dk_ref_gl PRIVATE DK_ASTC=1)
endif()

add_library(dk_audio SHARED
    "${DK_ROOT}/base/Audio/DkAudioEngine_SDL3/DkAudioEngine_SDL3.cpp"
    "${DK_ANDROID}/dk_mixer.cpp"
)
dk_android_library(dk_audio "${DK_ROOT}/base/Audio/DkAudioEngine_Miles/DkAudioEngine_Miles.dsp")
target_include_directories(dk_audio PRIVATE
    "${DK_ROOT}/base/Audio"
    "${DK_ROOT}/base/Audio/DkAudioEngine_SDL3"
    "${DK_ANDROID}/third_party"
)
target_link_libraries(dk_audio PRIVATE IonCommon)

# --- the game ---------------------------------------------------------------------
add_library(daikatana SHARED ${DAIKATANA_SRC})
dk_android_library(daikatana "${DK_ROOT}/base/daikatana.dsp")
target_link_libraries(daikatana PRIVATE IonCommon AndroidGraphicsLayer)
if(DK_ENABLE_NEURAL_AI)
    target_link_libraries(daikatana PRIVATE dk_neural_ai)
endif()

if(DK_HOST_BUILD)
    message(STATUS "Daikatana Android port, Linux host build: ${CMAKE_SIZEOF_VOID_P} byte pointers")
else()
    message(STATUS "Daikatana Android build: ${ANDROID_ABI}, ${CMAKE_SIZEOF_VOID_P} byte pointers")
endif()
