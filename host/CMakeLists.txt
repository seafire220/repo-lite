# The Linux runner, and pictures for it and the tests (stb, never in the firmware).
add_library(lite_host_support STATIC image.cpp scene.cpp websocket.cpp)
target_include_directories(lite_host_support PUBLIC .)
target_link_libraries(lite_host_support PUBLIC lite_stage)

add_executable(lite-host lite_host.cpp converse.cpp serve.cpp)
target_link_libraries(lite-host PRIVATE lite_host_support lite_core)
target_compile_definitions(lite-host PRIVATE LITE_ROOT="${PROJECT_SOURCE_DIR}" LITE_PAGE="${PROJECT_SOURCE_DIR}/core/page"
                                             LITE_LICENCES="${PROJECT_SOURCE_DIR}/docs/05-licences.md")
# libcurl, for lite-host serve's way to the AI services (computers only: never in the firmware, where the board's own
# HTTP client carries the same requests). Without it, serve has only its stand-in for them.
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  find_package(CURL QUIET)
endif()
if(CURL_FOUND)
  target_link_libraries(lite-host PRIVATE CURL::libcurl)
  target_compile_definitions(lite-host PRIVATE LITE_HAVE_CURL=1)
endif()
# OpenSSL, for the live camera's HTTPS on a computer (its certificate and its connections; computers only: the board
# does the same with mbedTLS). Without it, lite-host serve does not offer the live camera.
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  find_package(OpenSSL 3 QUIET)
endif()
if(OPENSSL_FOUND)
  add_library(lite_host_tls STATIC tls.cpp)
  target_include_directories(lite_host_tls PUBLIC .)
  target_link_libraries(lite_host_tls PUBLIC OpenSSL::SSL OpenSSL::Crypto)
  target_compile_definitions(lite_host_tls PUBLIC LITE_HAVE_OPENSSL=1)
  target_link_libraries(lite-host PRIVATE lite_host_tls)
endif()
