idf_component_register(SRCS "main.cpp" "web_server.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES lite esp_timer esp_lcd esp_http_server lwip
                       EMBED_FILES "../../fixtures/fixture-small.lpup"
                                   "../../shared/stage/motions/library.json"
                       # The settings page (core/page) and the licences' notices it shows (docs/05-licences.md).
                       EMBED_TXTFILES "../../core/page/index.html" "../../core/page/app.js" "../../core/page/style.css"
                                      "../../docs/05-licences.md")
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++20)
