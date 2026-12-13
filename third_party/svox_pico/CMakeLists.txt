# SVOX Pico (Android's external/svox, Apache-2.0; see PINNED.md), as the computer builds it (the board: firmware/components/svox_pico).
file(GLOB PICO_SOURCES ${CMAKE_CURRENT_LIST_DIR}/lib/*.c)
add_library(svox_pico STATIC ${PICO_SOURCES})
target_include_directories(svox_pico PUBLIC lib)
# Pico's plain POSIX platform everywhere (its own list stops at Windows, macOS and Linux, and calls a Mac big-endian).
target_compile_definitions(svox_pico PUBLIC PICO_PLATFORM=7)
# Its files use uintptr_t without <stdint.h> (Android's build supplied it): given to each, so they stay unchanged.
# Its fixed-point signal code lets sums and products wrap around, as they do on every chip it has run on:
# -fwrapv makes that defined, so no compiler can do otherwise (the board builds it the same way).
target_compile_options(svox_pico PRIVATE -O2 -w -include stdint.h -fwrapv -fno-strict-aliasing)
# Two of its own habits stop the undefined-behaviour checker (PINNED.md): on a 64-bit computer one of its memory
# pools starts 4 bytes off the 8 its allocator counts on (x86 reads such addresses; on the board's 32-bit RISC-V the
# pool is aligned for all it holds), and its phrasing reads the entry before an array, inside the same structure.
# Neither can fault, so those two checks are left off for its files alone, and every other check stays on.
target_compile_options(svox_pico PRIVATE -fno-sanitize=alignment,bounds)
