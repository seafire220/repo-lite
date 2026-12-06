add_executable(lite-tests main.cpp test_json.cpp test_puppet.cpp test_physics.cpp test_raster.cpp test_director.cpp)
target_link_libraries(lite-tests PRIVATE lite_host_support)
target_compile_definitions(lite-tests PRIVATE LITE_SHARED="${PROJECT_SOURCE_DIR}/shared")
add_test(NAME lite-tests COMMAND lite-tests)
