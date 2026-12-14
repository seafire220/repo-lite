# TweetNaCl (third_party/tweetnacl, public domain): the Ed25519 checking of signed updates, as the board builds it.
set(T ${CMAKE_CURRENT_LIST_DIR}/../../../third_party/tweetnacl)
idf_component_register(SRCS ${T}/tweetnacl.c
                       INCLUDE_DIRS ${T})
target_compile_options(${COMPONENT_LIB} PRIVATE -O2 -w)
