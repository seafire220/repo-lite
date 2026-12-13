# SVOX Pico (third_party/svox_pico, Apache-2.0): the board's free voice (L-014), as the board builds it.
set(P ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/svox_pico/lib)
file(GLOB PICO_SOURCES ${P}/*.c)
idf_component_register(SRCS ${PICO_SOURCES}
                       INCLUDE_DIRS ${P})
target_compile_definitions(${COMPONENT_LIB} PUBLIC PICO_PLATFORM=7)
# Its files use uintptr_t without <stdint.h>: given to each, so they stay unchanged. Its fixed-point signal code
# lets sums and products wrap around: -fwrapv makes that defined (third_party/svox_pico/CMakeLists.txt, PINNED.md).
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -w -include stdint.h -fwrapv -fno-strict-aliasing)
