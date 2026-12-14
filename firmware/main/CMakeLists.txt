# Standard's stylesheet for the phone's recorder, as record.css: embedded files are named by their file name, and the
# settings page has a style.css of its own.
configure_file(${CMAKE_CURRENT_LIST_DIR}/../../shared/core/companion/console/style.css ${CMAKE_CURRENT_BINARY_DIR}/record.css
               COPYONLY)
idf_component_register(SRCS "main.cpp" "web_server.cpp" "tls.cpp" "board_wifi.cpp" "board_secrets.cpp" "board_net.cpp" "board_card.cpp" "board_sound.cpp" "board_touch.cpp" "board_picture.cpp" "board_updates.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES lite esp_timer esp_lcd esp_http_server esp_https_server mbedtls lwip esp_wifi esp_netif esp_event nvs_flash nvs_sec_provider esp_http_client app_update esp_app_format fatfs sdmmc esp_driver_sdmmc esp_driver_jpeg
                       EMBED_FILES "../../fixtures/fixture-small.lpup"
                                   "../../shared/stage/motions/library.json"
                                   # The words over the character (DejaVu Sans, as Standard's) and the towns for the
                                   # weather (Standard's list, from GeoNames).
                                   "../../third_party/dejavu/DejaVuSans.ttf" "../../third_party/dejavu/DejaVuSans-Bold.ttf"
                                   "../../shared/core/companion/data/places.tsv.gz"
                       # The settings page (core/page) and the licences' notices it shows (docs/05-licences.md).
                       EMBED_TXTFILES "../../core/page/index.html" "../../core/page/app.js" "../../core/page/style.css"
                                      # The time zone tables (third_party/tzdata).
                                      "../../third_party/tzdata/zone1970.tab" "../../third_party/tzdata/zone.tab"
                                      "../../docs/05-licences.md"
                                      # The maker's public key, which updates must be signed with (Standard's own).
                                      "../../shared/device/config/update-key.pem"
                                      # The page a phone opens to record a gesture: Standard's own, unchanged.
                                      "../../shared/core/companion/console/record.html"
                                      "../../shared/core/companion/console/record.js"
                                      "${CMAKE_CURRENT_BINARY_DIR}/record.css")
target_compile_options(${COMPONENT_LIB} PRIVATE -std=gnu++20)
