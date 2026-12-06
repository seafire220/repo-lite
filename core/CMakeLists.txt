# The core: the conversation, the speech planner and memory. Nothing here is board-specific.
add_library(lite_core STATIC
  src/lite/core/listen.cpp
  src/lite/core/llm.cpp
  src/lite/core/planner.cpp
  src/lite/core/voice.cpp
)
target_include_directories(lite_core PUBLIC src)
target_link_libraries(lite_core PUBLIC lite_stage)
target_compile_options(lite_core PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
