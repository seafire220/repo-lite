# The Linux runner, and pictures for it and the tests (stb, never in the firmware).
add_library(lite_host_support STATIC image.cpp scene.cpp)
target_include_directories(lite_host_support PUBLIC .)
target_link_libraries(lite_host_support PUBLIC lite_stage)

add_executable(lite-host lite_host.cpp converse.cpp)
target_link_libraries(lite-host PRIVATE lite_host_support lite_core)
