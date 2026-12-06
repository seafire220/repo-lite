# The core: the conversation, the speech planner and memory. Nothing here is board-specific.
add_library(lite_core STATIC
  src/lite/core/listen.cpp
  src/lite/core/llm.cpp
  src/lite/core/onboard.cpp
  src/lite/core/planner.cpp
  src/lite/core/prompt.cpp
  src/lite/core/speech_text.cpp
  src/lite/core/syllables.cpp
  src/lite/core/voice.cpp
)
target_include_directories(lite_core PUBLIC src)
target_link_libraries(lite_core PUBLIC lite_stage PRIVATE babytalk_stt)
target_include_directories(lite_core PRIVATE ${PROJECT_SOURCE_DIR}/third_party/babytalk)
target_compile_options(lite_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
