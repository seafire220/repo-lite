// The settings page on the board: ESP-IDF's own web server (esp_http_server, Apache-2.0) hands every request to the
// core's Web (core/src/lite/core/web.hpp), which answers it as lite-host serve's server does on a computer. The page's
// files are built into the firmware (page.cpp).
#pragma once

#include <string>
#include <vector>

#include "lite/core/web.hpp"

namespace lite::firmware {

// The page's files, from the firmware: index.html, app.js, style.css, and the licences' notices (licences.txt).
core::Web::Page page_files();

// Answers the page on port 80 from now on; false (and why) when the server could not start.
bool start_web(core::Web& web, std::string& why);

// The live camera's HTTPS (Standard's tls.py): gives `web` what it needs to serve the phone's pages on port 443 over
// a certificate made on the device (kept in `folder`, on the card), while the owner has the live camera on.
void offer_https(core::Web& web, std::string folder);

}  // namespace lite::firmware
