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
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES DK_ARCH DK_SYSROOT DK_CLANG_VERSION)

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
else()
    message(FATAL_ERROR "toolchain-linux32.cmake: DK_ARCH=armhf or i386")
endif()

set(CMAKE_C_COMPILER clang-${DK_CLANG_VERSION})
set(CMAKE_CXX_COMPILER clang++-${DK_CLANG_VERSION})
set(CMAKE_C_COMPILER_TARGET ${DK_TRIPLE})
set(CMAKE_CXX_COMPILER_TARGET ${DK_TRIPLE})
set(CMAKE_SYSROOT "${DK_SYSROOT}")

# clang's resource directory, put together: its headers from the host's clang (libclang-common), compiler-rt built
# for the target from the root (libclang-rt-<N>-dev has the libraries only)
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
set(CMAKE_C_FLAGS_INIT "${DK_ARCH_FLAGS} -resource-dir=${DK_RESOURCE_DIR}")
set(CMAKE_CXX_FLAGS_INIT "${DK_ARCH_FLAGS} -resource-dir=${DK_RESOURCE_DIR}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-fuse-ld=lld -resource-dir=${DK_RESOURCE_DIR}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "-fuse-ld=lld -resource-dir=${DK_RESOURCE_DIR}")

set(CMAKE_FIND_ROOT_PATH "${DK_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# SDL3, built for the target, is installed outside the root
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE BOTH)
