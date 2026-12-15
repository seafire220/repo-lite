# The stage: the puppet, its physics and the renderer. Nothing here is board-specific.
add_library(lite_stage STATIC
  src/lite/backdrop.cpp
  src/lite/fx.cpp
  src/lite/json.cpp
  src/lite/overlay.cpp
  src/lite/paint.cpp
  src/lite/puppet.cpp
  src/lite/physics.cpp
  src/lite/raster.cpp
  src/lite/stage.cpp
  src/lite/director/behaviour.cpp
  src/lite/director/commands.cpp
  src/lite/director/director.cpp
  src/lite/director/live.cpp
  src/lite/director/mapping.cpp
  src/lite/director/motion.cpp
  src/lite/director/speech.cpp
  src/lite/director/touch.cpp
)
target_include_directories(lite_stage PUBLIC src)
target_link_libraries(lite_stage PRIVATE stb_truetype)
target_compile_options(lite_stage PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
