idf_component_register(SRCS "main.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES lite esp_timer esp_lcd
                       EMBED_FILES "../../fixtures/fixture-small.lpup"
                                   "../../shared/stage/motions/library.json")
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++20)
