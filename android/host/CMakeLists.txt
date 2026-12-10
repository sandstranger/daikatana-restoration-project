# -----------------------------------------------------------------------------
# The Android port of Daikatana built for Linux x86_64, to run it under ASan and
# UBSan (no Android device or emulator needed). The same sources, the same
# compat layer (android/include/dk_android_compat.h, libdk_platform.so) and the
# same "DLLs as shared libraries" layout as android/Android.cmake; what is
# Android's alone stays out (__ANDROID__: GLES contexts, ANGLE, Swappy, JNA
# settings): the renderer gets a desktop OpenGL 2.1 context through glad.
#
#   cmake -S android/host -B build -G Ninja -DCMAKE_C_COMPILER=clang \
#         -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_PREFIX_PATH=<SDL3 install>
#   ninja -C build
#
# then android/host/run_sanitizers.sh (the game's folder, maps, the reports).
# Scenarios: mkscen.py (maps in turn by gamemap, play, save, load), permap.sh
# (one map per run), mkcross.py (a savegame loaded by a new process),
# mkinput.py + input_harness.c (console, keys, mouse, gamepad hotplug, menu).
# savegame_audit.py: the savegame field tables against their structs.
# -DDK_HOST_OPT=O3_LTO: -O3 + -flto=full. 32 bit (ILP32, as armeabi-v7a): i386
# or armhf through android/host/toolchain-linux32.cmake, a Debian/Ubuntu root of
# that architecture as the sysroot, run in it (armhf under qemu-arm: it faults
# on the misaligned ldrd/ldm/vldr ARMv7 faults on).
#
# The UBSan checks that matter most for armeabi-v7a are on by default:
# alignment (a misaligned double/int64/float or a merged load is a SIGBUS on
# ARMv7: ldrd/ldm/vldr), float-cast-overflow (an out of range float to integer
# conversion saturates on ARM, wraps on x86), shift (ARM shifts by the low
# byte of the count, x86 by its low 5 bits).
# -----------------------------------------------------------------------------
cmake_minimum_required(VERSION 3.25)
project(DaikatanaHost C CXX)

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "android/host builds the Android port for Linux only")
endif()

option(DK_HOST_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" ON)

find_package(SDL3 CONFIG REQUIRED)
# the headers come with SDL3::SDL3 too (every target links it); Android.cmake names them as well
get_target_property(SDL3_INCLUDE_DIR SDL3::Headers INTERFACE_INCLUDE_DIRECTORIES)
set(SDL3_LIBRARY SDL3::SDL3)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# DK_HOST_OPT=O3_LTO: -O3 and full LTO (each library optimized whole, as the app's -flto builds them): the optimizer
# sees across files and exploits undefined behaviour it could not see per file. lld does the LTO link.
set(DK_HOST_OPT "default" CACHE STRING "default (RelWithDebInfo) or O3_LTO")
if(DK_HOST_OPT STREQUAL "O3_LTO")
    add_compile_options(-O3 -g -flto=full)
    add_link_options(-O3 -flto=full -fuse-ld=lld)
elseif(NOT DK_HOST_OPT STREQUAL "default")
    message(FATAL_ERROR "DK_HOST_OPT: default or O3_LTO")
endif()

# The flags app/build.gradle gives every native library of the app
add_compile_options(-fno-strict-aliasing -fwrapv -fsigned-char -Dstrnicmp=strncasecmp -Dstricmp=strcasecmp
    $<$<COMPILE_LANGUAGE:CXX>:-Wno-c++11-narrowing>)
# _FILE_OFFSET_BITS=64: what keeps a 32 bit glibc's readdir/stat from failing with EOVERFLOW on 64 bit inode numbers
# (bionic's are 64 bit anyway). OFF with toolchain-linux32.cmake's DK_ARMV7_DATA_MODEL: the LFS structs of glibc
# change layout under -malign-double; the game folder has to be on a file system with 32 bit inode numbers then.
option(DK_HOST_LFS "Build with _FILE_OFFSET_BITS=64" ON)
if(DK_HOST_LFS)
    add_compile_options(-D_FILE_OFFSET_BITS=64)
endif()
# -fms-compatibility (Android.cmake) makes clang leave __GNUC__ undefined: glibc's C++ headers need it (bionic's do
# not). Not for C: there it also leaves __STDC__ undefined, which glibc refuses along with __GNUC__.
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fgnuc-version=4.2.1>)

# "undefined" alone for the armhf build run under qemu-arm: ASan's 32 bit shadow layout does not hold there (a CHECK on
# the addresses qemu maps); the 32 bit memory errors come from the i386 build, run natively
set(DK_HOST_SANITIZERS "address,undefined" CACHE STRING "the -fsanitize= list")
if(DK_HOST_SANITIZE)
    add_compile_options(
        -fsanitize=${DK_HOST_SANITIZERS}
        -fno-omit-frame-pointer
        -fno-optimize-sibling-calls
        # every report of a run, not only the first (run_sanitizers.sh: halt_on_error=0)
        -fsanitize-recover=${DK_HOST_SANITIZERS}
    )
    add_link_options(-fsanitize=${DK_HOST_SANITIZERS})
endif()

# the libraries find each other (dlopen by name, android/dk_platform.cpp) next to the executable
set(CMAKE_BUILD_RPATH "$ORIGIN")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# Android.cmake links the renderer and the game with the app's AndroidGraphicsLayer (Swappy, ANGLE's cache):
# Android-only code, not built here
add_library(AndroidGraphicsLayer INTERFACE)

set(DK_HOST_BUILD ON CACHE BOOL "The Android port built for Linux" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../.." daikatana)

add_executable(daikatana_host "${CMAKE_CURRENT_SOURCE_DIR}/host_main.cpp")
target_link_libraries(daikatana_host PRIVATE daikatana SDL3::SDL3)

# run_sanitizers.sh's input: LD_PRELOAD'ed, feeds the game keys, mouse and a hotplugged gamepad from a script
add_library(dk_input_harness SHARED "${CMAKE_CURRENT_SOURCE_DIR}/input_harness.c")
target_link_libraries(dk_input_harness PRIVATE SDL3::SDL3 dl)
# not instrumented: the harness is not under test
target_compile_options(dk_input_harness PRIVATE -fno-sanitize=all)
