# -----------------------------------------------------------------------------
# 32 bit Linux targets of the host build (android/host), ILP32 like armeabi-v7a:
#
#   -DCMAKE_TOOLCHAIN_FILE=android/host/toolchain-linux32.cmake
#   -DDK_ARCH=armhf|i386 -DDK_SYSROOT=<a Debian/Ubuntu root of that architecture>
#
# The root (debootstrap) holds the C/C++ libraries and headers, compiler-rt for
# the sanitizers (libclang-rt-<N>-dev) and Mesa for the offscreen EGL context;
# the build is run inside it (armhf under qemu-arm, which faults on the
# misaligned ldrd/ldm/vldr ARMv7 hardware faults on). armhf: ARM state, NEON
# and VFPv3-D16 like armeabi-v7a (hard float: the root's ABI; armeabi-v7a is
# softfp, the same code otherwise).
# -----------------------------------------------------------------------------
set(CMAKE_SYSTEM_NAME Linux)
# the compiler checks' projects get them too
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DK_ARCH DK_SYSROOT DK_CLANG_VERSION DK_ARMV7_DATA_MODEL)

if(NOT DK_SYSROOT OR NOT EXISTS "${DK_SYSROOT}/usr/include")
    message(FATAL_ERROR "toolchain-linux32.cmake: DK_SYSROOT=<root of the target architecture>")
endif()
# clang finds libstdc++'s headers as <root>/lib/gcc/<triple>/<N>/../../../../include/c++/<N> and the depfiles keep
# that path made short: <root>/include/c++/<N>. A merged-/usr root has no /include: ninja then takes those headers
# for missing and rebuilds everything every time. <root>/include -> usr/include (the root belongs to root: sudo ln).
if(NOT EXISTS "${DK_SYSROOT}/include")
    message(WARNING "toolchain-linux32.cmake: no ${DK_SYSROOT}/include - every build will rebuild everything "
        "(sudo ln -s usr/include ${DK_SYSROOT}/include)")
endif()
set(DK_CLANG_VERSION "18" CACHE STRING "the clang the root's compiler-rt was built for")

if(DK_ARCH STREQUAL "armhf")
    set(CMAKE_SYSTEM_PROCESSOR arm)
    set(DK_TRIPLE arm-linux-gnueabihf)
    # armeabi-v7a: ARMv7-A, NEON, ARM state (ANDROID_ARM_MODE=arm)
    set(DK_ARCH_FLAGS "-march=armv7-a -mfpu=neon -mfloat-abi=hard -marm")
elseif(DK_ARCH STREQUAL "i386")
    set(CMAKE_SYSTEM_PROCESSOR i686)
    set(DK_TRIPLE i686-linux-gnu)
    # SSE for floats (x87 keeps 80 bit intermediates no ARM or x86_64 build has)
    set(DK_ARCH_FLAGS "-march=i686 -msse2 -mfpmath=sse")
    # -DDK_ARMV7_DATA_MODEL=ON: armeabi-v7a's data model natively, without an emulator. ARM EABI aligns double and
    # long long members to 8 (i386 SysV: 4), so the structs lay out as on the phone and UBSan reports an 8-byte value
    # at a 4 mod 8 address (an ARMv7 LDRD / VLDR / NEON fault); long double is double as on ARM (a 12-byte x87 one
    # aligned to 8 would not even compile in libstdc++'s <cmath>). It changes the layout of structs with 8-byte
    # members, so SDL3 has to be built with the same flags, and the C library is reached without
    # _FILE_OFFSET_BITS=64 (DK_HOST_LFS OFF): its LFS struct stat moves st_size under -malign-double, its plain
    # structs do not. Without LFS a 32 bit glibc fails on 64 bit inode numbers: the game folder on ext4, not /mnt.
    if(DK_ARMV7_DATA_MODEL)
        string(APPEND DK_ARCH_FLAGS " -malign-double -mlong-double-64")
        set(DK_HOST_LFS OFF CACHE BOOL "" FORCE)
    endif()
else()
    message(FATAL_ERROR "toolchain-linux32.cmake: DK_ARCH=armhf or i386")
endif()

# the distribution's (or apt.llvm.org's) clang by its full path: another clang-N may come first on PATH
set(CMAKE_C_COMPILER /usr/bin/clang-${DK_CLANG_VERSION})
set(CMAKE_CXX_COMPILER /usr/bin/clang++-${DK_CLANG_VERSION})
set(CMAKE_C_COMPILER_TARGET ${DK_TRIPLE})
set(CMAKE_CXX_COMPILER_TARGET ${DK_TRIPLE})
set(CMAKE_SYSROOT "${DK_SYSROOT}")

# The sanitizer runtimes for the target: the host clang's own when it has them (apt.llvm.org's libclang-rt-<N>-dev
# carries i386 next to x86_64), else a resource directory put together: the host clang's headers (libclang-common)
# and compiler-rt built for the target from the root (libclang-rt-<N>-dev of that architecture).
if(DK_ARCH STREQUAL "armhf")
    set(DK_RT_SUFFIX armhf)
else()
    set(DK_RT_SUFFIX i386)
endif()
set(DK_HOST_RT "/usr/lib/llvm-${DK_CLANG_VERSION}/lib/clang/${DK_CLANG_VERSION}/lib/linux/libclang_rt.asan-${DK_RT_SUFFIX}.so")
if(EXISTS "${DK_HOST_RT}")
    set(DK_RESOURCE_FLAG "")
else()
    set(DK_RESOURCE_DIR "${CMAKE_BINARY_DIR}/dk-clang-resource")
    file(MAKE_DIRECTORY "${DK_RESOURCE_DIR}")
    if(NOT EXISTS "${DK_RESOURCE_DIR}/include")
        file(CREATE_LINK "/usr/lib/llvm-${DK_CLANG_VERSION}/lib/clang/${DK_CLANG_VERSION}/include"
            "${DK_RESOURCE_DIR}/include" SYMBOLIC)
    endif()
    if(NOT EXISTS "${DK_RESOURCE_DIR}/lib")
        file(CREATE_LINK "${DK_SYSROOT}/usr/lib/llvm-${DK_CLANG_VERSION}/lib/clang/${DK_CLANG_VERSION}/lib"
            "${DK_RESOURCE_DIR}/lib" SYMBOLIC)
    endif()
    set(DK_RESOURCE_FLAG "-resource-dir=${DK_RESOURCE_DIR}")
endif()
set(CMAKE_C_FLAGS_INIT "${DK_ARCH_FLAGS} ${DK_RESOURCE_FLAG}")
set(CMAKE_CXX_FLAGS_INIT "${DK_ARCH_FLAGS} ${DK_RESOURCE_FLAG}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld ${DK_RESOURCE_FLAG}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld ${DK_RESOURCE_FLAG}")

set(CMAKE_FIND_ROOT_PATH "${DK_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# SDL3, built for the target, is installed outside the root
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
