# Linux riscv64 (VisionFive 2 class boards). Every dependency is linked
# statically except SDL2: the board's own SDL2 carries the video and audio
# backends for its display stack (KMS/DRM, Wayland, a vendor GPU driver), so
# the game links SDL2 dynamically and the package does not ship one.
set(VCPKG_TARGET_ARCHITECTURE riscv64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME Linux)
if(PORT STREQUAL "sdl2")
    set(VCPKG_LIBRARY_LINKAGE dynamic)
endif()
