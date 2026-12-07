# -----------------------------------------------------------------------------
# ironman2_probe - CMake recipe (verified against devkitPro's CMake platform).
#
# The probe itself is normally built with the devkitPro Makefile template in this
# directory (`make`), because that is the smallest reproducible path.  This
# CMakeLists.txt exists to verify the CMake recipe that the real port should use
# and to make nx/docs/PLATFORM.md's CMake section compile-verified.
#
# Configure + build (from PowerShell):
#   C:\devkitPro\msys2\usr\bin\bash.exe -lc "export DEVKITPRO=/opt/devkitpro;
#     export DEVKITA64=/opt/devkitpro/devkitA64;
#     cd /j/.../nx/tools/probe &&
#     cmake -S . -B build-cmake -G 'Unix Makefiles' \
#           -DCMAKE_TOOLCHAIN_FILE=/opt/devkitpro/cmake/Switch.cmake \
#           -DCMAKE_BUILD_TYPE=Release &&
#     cmake --build build-cmake -j4"
#
# Link order (mirrors the Makefile, which was link-tested order by order):
#   -lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lstdc++  then devkitPro's own
#   -lnx -lm (CMAKE_*_STANDARD_LIBRARIES).
#   * libglapi must come after BOTH libGLESv1_CM and libEGL (both reference
#     _glapi_*), so it is listed last here.
#   * libstdc++ is needed because libEGL.a embeds mesa's C++ nv50 codegen.
#   * libm is supplied by the platform as a standard library, at the very end.
# -----------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.13)

project(ironman2_probe C)

add_executable(ironman2_probe
    source/main.c
    source/memprobe.c
)

# portlibs/switch/include is NOT added automatically by the devkitPro platform
# (only libnx/include is); EGL/, GLES/ and SDL2/ headers live there.
target_include_directories(ironman2_probe PRIVATE
    source
    ${DEVKITPRO}/portlibs/switch/include
)

target_link_libraries(ironman2_probe PRIVATE
    GLESv1_CM
    EGL
    glapi
    drm_nouveau
    stdc++
)

# Produces ironman2_probe.nro (and the .nacp) next to the .elf in the build dir.
nx_create_nro(ironman2_probe)
