# The stage: the puppet, its physics and the renderer. Nothing here is board-specific.
add_library(lite_stage STATIC
  src/lite/json.cpp
  src/lite/puppet.cpp
  src/lite/physics.cpp
  src/lite/raster.cpp
)
target_include_directories(lite_stage PUBLIC src)
target_compile_options(lite_stage PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion)
