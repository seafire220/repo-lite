# QR Code generator (github.com/nayuki/QR-Code-generator, MIT; see PINNED.md), its C version, as the board builds it
# (firmware/components/qrcodegen).
add_library(qrcodegen STATIC qrcodegen.c)
target_include_directories(qrcodegen PUBLIC .)
target_compile_options(qrcodegen PRIVATE -O2 -w)
