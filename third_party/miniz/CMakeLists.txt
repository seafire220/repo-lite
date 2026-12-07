# miniz (github.com/richgel999/miniz, MIT; see PINNED.md): the zip reader and inflate that open Lite's character
# files, built as the board builds it (firmware/components/miniz): reading only, from memory, no clock.
add_library(miniz STATIC miniz.c)
# Included as "miniz/miniz.h": on the chip, ESP-IDF's ROM has a cut-down miniz.h of its own.
target_include_directories(miniz PUBLIC ..)
target_compile_definitions(miniz PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_DEFLATE_APIS
                                        MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_compile_options(miniz PRIVATE -O2 -w)
