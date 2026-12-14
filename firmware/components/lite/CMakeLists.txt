# The stage and core, as the computer builds them (../../../stage, ../../../core): the same sources on the board.
set(ROOT ${CMAKE_CURRENT_LIST_DIR}/../../..)
file(GLOB STAGE_SOURCES ${ROOT}/stage/src/lite/*.cpp ${ROOT}/stage/src/lite/director/*.cpp)
file(GLOB CORE_SOURCES ${ROOT}/core/src/lite/core/*.cpp)
idf_component_register(SRCS ${STAGE_SOURCES} ${CORE_SOURCES}
                       INCLUDE_DIRS ${ROOT}/stage/src ${ROOT}/core/src
                       PRIV_REQUIRES babytalk miniz qrcodegen stb_truetype svox_pico tweetnacl pthread)
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++20 -O2)
