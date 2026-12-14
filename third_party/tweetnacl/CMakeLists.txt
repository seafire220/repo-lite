# TweetNaCl (public domain; see PINNED.md): the Ed25519 checking of signed updates, as the computer builds it (the
# board: firmware/components/tweetnacl).
add_library(tweetnacl STATIC ${CMAKE_CURRENT_LIST_DIR}/tweetnacl.c)
target_include_directories(tweetnacl PUBLIC ${CMAKE_CURRENT_LIST_DIR})
target_compile_options(tweetnacl PRIVATE -O2 -w)
