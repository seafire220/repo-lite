# Standard's stylesheet for the phone's recorder, as record.css: embedded files are named by their file name, and the
# settings page has a style.css of its own.
configure_file(${CMAKE_CURRENT_LIST_DIR}/../../shared/core/companion/console/style.css ${CMAKE_CURRENT_BINARY_DIR}/record.css
               COPYONLY)
idf_component_register(SRCS "main.cpp" "web_server.cpp" "tls.cpp" "board_wifi.cpp" "board_secrets.cpp" "board_net.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES lite esp_timer esp_lcd esp_http_server esp_https_server mbedtls lwip esp_wifi esp_netif esp_event nvs_flash nvs_sec_provider esp_http_client
                       EMBED_FILES "../../fixtures/fixture-small.lpup"
                                   "../../shared/stage/motions/library.json"
                       # The settings page (core/page) and the licences' notices it shows (docs/05-licences.md).
                       EMBED_TXTFILES "../../core/page/index.html" "../../core/page/app.js" "../../core/page/style.css"
                                      "../../docs/05-licences.md"
                                      # The page a phone opens to record a gesture: Standard's own, unchanged.
                                      "../../shared/core/companion/console/record.html"
                                      "../../shared/core/companion/console/record.js"
                                      "${CMAKE_CURRENT_BINARY_DIR}/record.css")
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++20)
