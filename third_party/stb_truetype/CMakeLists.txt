# stb_truetype (github.com/nothings/stb, MIT or public domain; see PINNED.md): the font rasteriser for the words
# drawn over the character, built as the board builds it (firmware/components/stb_truetype).
add_library(stb_truetype STATIC lite_stb_truetype.c)
target_include_directories(stb_truetype PUBLIC .)
target_compile_options(stb_truetype PRIVATE -O2 -w)
