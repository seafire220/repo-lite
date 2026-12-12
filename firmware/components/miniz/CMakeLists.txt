# miniz (third_party/miniz, MIT): the zip reader and inflate that open Lite's character files, and the compressor
# for the zips Lite makes (backups), as the computer builds it: miniz's own zip writer left out, from memory, no clock.
set(M ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/miniz)
# Included as "miniz/miniz.h": ESP-IDF's ROM has a cut-down miniz.h of its own, without the zip reader.
idf_component_register(SRCS ${M}/miniz.c
                       INCLUDE_DIRS ${M}/..)
target_compile_definitions(${COMPONENT_LIB} PUBLIC MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ARCHIVE_WRITING_APIS
                                                   MINIZ_NO_ZLIB_COMPATIBLE_NAMES)
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -w)
