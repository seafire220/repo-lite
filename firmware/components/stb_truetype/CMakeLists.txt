# stb_truetype (third_party/stb_truetype, MIT or public domain): the font rasteriser for the words drawn over the
# character, as the computer builds it.
set(T ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/stb_truetype)
idf_component_register(SRCS ${T}/lite_stb_truetype.c
                       INCLUDE_DIRS ${T})
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -w)
