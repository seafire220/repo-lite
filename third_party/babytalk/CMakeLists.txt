# BabyTalk's speech-to-text engine (github.com/tlack/babytalk, MIT; see PINNED.md), built for a computer: its
# portable C kernels, which compute exactly what the board's do. The board builds the same files with its vector
# unit and both cores (firmware/components/babytalk).
add_library(babytalk_stt STATIC
  mmrt/mmrt.c
  mmrt/mmrt_ref.c
  mmrt/mmrt_port.c
  mmrt/mmrt_f32.c
  stt/stt_core.c
  stt/kws.c
  lite_vocab.c
)
target_include_directories(babytalk_stt PUBLIC mmrt stt)
target_compile_options(babytalk_stt PRIVATE -O2)
target_link_libraries(babytalk_stt PUBLIC m)
