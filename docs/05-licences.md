# Licences: what Lite's firmware and tools use

Every third-party part, its licence, and what the licence asks of us. The firmware's notices (this list and the
licence texts) ship with the device, as Standard's do (its docs/34-licences.md); the settings page shows them (`/licences`).

## In the firmware (on the device)

| Part | Licence | What it asks |
|---|---|---|
| ESP-IDF (Espressif's framework: FreeRTOS, drivers, networking, its web servers for the settings page and the live camera's HTTPS, TLS and the certificate the device makes for it, through mbedTLS) | Apache-2.0 (FreeRTOS: MIT; lwIP: BSD-3-Clause; mbedTLS: Apache-2.0) | Keep the notices; state changes to its files (we make none) |
| Waveshare's board package for the 7B (`waveshare/esp32_p4_wifi6_touch_lcd_7b`) | Apache-2.0 | Keep the notices |
| The screen's driver (`espressif/esp_lcd_ek79007`) | Apache-2.0 | Keep the notices |
| The touch driver (`espressif/esp_lcd_touch_gt911`) | Apache-2.0 | Keep the notices |
| LVGL, and Espressif's adapter for it (`lvgl/lvgl`, `espressif/esp_lvgl_adapter`) | MIT, Apache-2.0 | Keep the notices |
| The sound driver (`espressif/esp_codec_dev`) | Espressif's modified MIT | Use it only with Espressif chips (Lite's board is one); keep its notice |
| BabyTalk's speech-to-text engine (`third_party/babytalk/`: its inference runtime, front end and decoding) | MIT (Thomas Lackner); parts of its runtime adapted from Espressif's ESP-DL (MIT) | Keep the notice |
| miniz (`third_party/miniz/`: the zip reader and inflate that open character files, and the compressor for backups) | MIT (Rich Geldreich, RAD Game Tools, Valve Software) | Keep the notice |
| QR Code generator (`third_party/qrcodegen/`: the QR code the settings page shows for a phone to record a gesture with) | MIT (Project Nayuki) | Keep the notice (under *Notices* below) |
| Wi-Fi through the board's ESP32-C6 (`espressif/esp_wifi_remote`, `espressif/esp_hosted`, and `espressif/wifi_remote_over_eppp` and `espressif/eppp_link` that the first brings) | Apache-2.0 | Keep the notices |
| The time zones' rules (`core/src/lite/core/posix_zones.inc`, made by `tools/make_posix_zones.py` from the IANA time zone database's files) | Public domain | Nothing |
| SVOX Pico (`third_party/svox_pico/`: the board's own voice, L-014; from Android's source, unchanged) | Apache-2.0 (SVOX AG) | Keep its notice (`lib/NOTICE`, under *Notices* below) and give the licence's text (below); state changes to its files (we make none) |
| The time zone tables (`third_party/tzdata/`: `zone1970.tab` and `zone.tab` from IANA's time zone database) | Public domain | Nothing |
| stb_truetype (`third_party/stb_truetype/`: the font rasteriser for the words over the character) | MIT (Sean Barrett), or the public domain | Keep the notice |
| TweetNaCl (`third_party/tweetnacl/`: the Ed25519 check of signed updates, L-018) | Public domain (Bernstein, van Gastel, Janssen, Lange, Schwabe, Smetsers) | Nothing |
| The DejaVu fonts, Sans and Sans Bold (`third_party/dejavu/`: the words over the character, as on Standard) | Bitstream Vera's licence, with DejaVu's changes in the public domain and the Arev fonts' notice | Keep the notices with every copy (under *Notices* below); not sold by themselves; a changed font not called Bitstream or Vera |
| The accent-folding table for searching towns (`core/src/lite/core/fold_table.inc`) and the wake word's table of characters (`core/src/lite/core/wake_table.inc`), both made by `tools/make_fold_table.py` from the Unicode Character Database, through Python's `unicodedata` | Unicode License v3 (Unicode, Inc.) | Keep its copyright and permission notice: under *Notices* below, and at the head of the folding table's file |
| The towns for the weather (the main project's `core/companion/data/places.tsv.gz`, from GeoNames' cities15000; from `shared/`, built into the firmware) | CC BY 4.0 (GeoNames) | **Credit**, a link to the licence, and that it was changed (cut down to a few fields): "Towns from GeoNames (geonames.org), CC BY 4.0." on the settings page's *Your day* tab, as Standard's |
| Lite's own code (`stage/`, `core/`, `firmware/`), the settings page (`core/page/`) among it | The owner's (all rights reserved) | |

The animation library (`shared/stage/motions/library.json`) and everything else from the main project is the
owner's own work, but for the towns (GeoNames', above).

## On the microSD card (data, not code)

| Part | Licence | What it asks |
|---|---|---|
| The built-in background pictures (`card/backgrounds/`, drawn by the main project's code and recorded from it) | The owner's own | |
| What a phone needs to read movement in its browser (`mocap/`, put on the card by `tools/fetch_mocap_assets.py`): MediaPipe for the web (`@mediapipe/tasks-vision` 1.2.3) and its face landmarker and pose landmarker (lite) models, by Google | Apache-2.0 (the package says so; the models' cards say the same) | The licence's text to whoever receives them (under *Notices* below): the device gives them, unchanged, to the owner's phone when it records a gesture, and the recorder page links to these notices (`/licences`); the `LICENSE` beside the files says so too |
| The board's own voice, British English (`voice/en-GB_ta.bin` and `voice/en-GB_kh0_sg.bin`: SVOX Pico's language files, from Android's source, unchanged; `card/voice/`) | Apache-2.0 (SVOX AG) | As Pico's engine, above (its notice under *Notices* below) |
| The speech model for listening on the board (`citrinet256_noisy_int8.mmrt`): BabyTalk's conversion and fine-tuning of NVIDIA's `stt_en_citrinet_256_ls` | CC-BY-4.0 | Credit: "derived from stt_en_citrinet_256_ls by NVIDIA, licensed CC-BY-4.0; converted and fine-tuned by BabyTalk", shown with the device's notices |

## On the flashing page (a web page, never in the firmware)

The page that puts Lite on a board from Chrome or Edge (`flash/`, `docs/09-flashing.md`), published with the firmware
and a zip of the card's files above (each part of those as listed there; the zip carries this list as `LICENCES.md`).

| Part | Licence | What it asks |
|---|---|---|
| esptool-js 0.7.1 (`third_party/esptool-js/`: Espressif's flasher for the browser, its own browser bundle unchanged) | Apache-2.0 (Espressif Systems) | Keep the notice and give the licence's text: the page's *Licences and notices* links it |
| pako 2.1.0, in esptool-js's bundle (its deflate and inflate) | MIT (Vitaly Puzrin, Andrei Tuputcyn); its zlib port under zlib's licence | Keep both notices: the page links them (`pako-LICENSE`, `pako-zlib-notice.txt`) |
| atob-lite 2.0.0, in esptool-js's bundle | MIT (Hugh Kennedy) | Keep the notice: the page links it |
| Espressif's flasher stubs, in esptool-js's bundle (run in the chip's memory while it writes; never kept on it) | Apache-2.0 or MIT (esp-flasher-stub), at the user's choice | Under esptool-js's Apache-2.0 notice |
| The page itself (`flash/`), its MD5 and the site's builder (`tools/make_flash_site.py`) | The owner's (all rights reserved) | |

## Only on a computer (never in the firmware)

| Part | Licence | Where |
|---|---|---|
| stb_image, stb_image_write | MIT (or public domain) | `host/` (the Linux runner and tests) |
| OpenSSL (libssl, libcrypto) | Apache-2.0 | `host/` (`lite-host serve`'s HTTPS for the live camera, and the certificate it makes; the board does the same with ESP-IDF's mbedTLS) |
| CMU Flite, and SVOX Pico's own command (the `flite` and `pico2wave` commands) | BSD-style; Apache-2.0 | `tools/free_voice_check.py`, on a computer: the candidates for the board's free voice, measured (L-014); Flite is never in the firmware (Pico's engine is, above) |
| The Python qrcode package (Standard's cards' QR codes, recorded by `tools/record_standard/record_cards.py`) | BSD-3-Clause | On a computer and in CI only |
| libcurl | curl's licence (MIT-style) | `host/` (`lite-host serve`'s way to the AI services on a computer; the board's own HTTP client does it there) |
| Playwright and its Chromium | Apache-2.0, BSD-3-Clause | `tools/check_page/` (the settings page's check in a browser, on a computer and in CI) |
| The test recordings (`fixtures/speech/`), spoken by the Kokoro voice | Apache-2.0 (the voice) | `tests/` only |
| The Kokoro voice, for the demonstration conversation's replies (`tools/converse/make_voice.py`, through sherpa-onnx; it reads English through espeak-ng's data, which is GPL) | Apache-2.0 (the voice and sherpa-onnx), GPL-3.0 (espeak-ng's data) | Only on a computer, to make recordings; neither is ever in the firmware or the repository |
| Character Studio's chain and its dependencies (numpy, Pillow, SciPy, the See-through model, the image2live2d rigger) | As listed in the main project's docs/34-licences.md | `studio/`, Character Studio Lite, on the buyer's computer |

## Notices

The DejaVu fonts' licence and notices (`third_party/dejavu/LICENSE`):

```
Fonts are (c) Bitstream (see below). DejaVu changes are in public domain.
Glyphs imported from Arev fonts are (c) Tavmjong Bah (see below)


Bitstream Vera Fonts Copyright
------------------------------

Copyright (c) 2003 by Bitstream, Inc. All Rights Reserved. Bitstream Vera is
a trademark of Bitstream, Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy
of the fonts accompanying this license ("Fonts") and associated
documentation files (the "Font Software"), to reproduce and distribute the
Font Software, including without limitation the rights to use, copy, merge,
publish, distribute, and/or sell copies of the Font Software, and to permit
persons to whom the Font Software is furnished to do so, subject to the
following conditions:

The above copyright and trademark notices and this permission notice shall
be included in all copies of one or more of the Font Software typefaces.

The Font Software may be modified, altered, or added to, and in particular
the designs of glyphs or characters in the Fonts may be modified and
additional glyphs or characters may be added to the Fonts, only if the fonts
are renamed to names not containing either the words "Bitstream" or the word
"Vera".

This License becomes null and void to the extent applicable to Fonts or Font
Software that has been modified and is distributed under the "Bitstream
Vera" names.

The Font Software may be sold as part of a larger software package but no
copy of one or more of the Font Software typefaces may be sold by itself.

THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF COPYRIGHT, PATENT,
TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL BITSTREAM OR THE GNOME
FOUNDATION BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, INCLUDING
ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL DAMAGES,
WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF
THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM OTHER DEALINGS IN THE
FONT SOFTWARE.

Except as contained in this notice, the names of Gnome, the Gnome
Foundation, and Bitstream Inc., shall not be used in advertising or
otherwise to promote the sale, use or other dealings in this Font Software
without prior written authorization from the Gnome Foundation or Bitstream
Inc., respectively. For further information, contact: fonts at gnome dot
org.

Arev Fonts Copyright
------------------------------

Copyright (c) 2006 by Tavmjong Bah. All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining
a copy of the fonts accompanying this license ("Fonts") and
associated documentation files (the "Font Software"), to reproduce
and distribute the modifications to the Bitstream Vera Font Software,
including without limitation the rights to use, copy, merge, publish,
distribute, and/or sell copies of the Font Software, and to permit
persons to whom the Font Software is furnished to do so, subject to
the following conditions:

The above copyright and trademark notices and this permission notice
shall be included in all copies of one or more of the Font Software
typefaces.

The Font Software may be modified, altered, or added to, and in
particular the designs of glyphs or characters in the Fonts may be
modified and additional glyphs or characters may be added to the
Fonts, only if the fonts are renamed to names not containing either
the words "Tavmjong Bah" or the word "Arev".

This License becomes null and void to the extent applicable to Fonts
or Font Software that has been modified and is distributed under the 
"Tavmjong Bah Arev" names.

The Font Software may be sold as part of a larger software package but
no copy of one or more of the Font Software typefaces may be sold by
itself.

THE FONT SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT
OF COPYRIGHT, PATENT, TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL
TAVMJONG BAH BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
INCLUDING ANY GENERAL, SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL
DAMAGES, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
FROM, OUT OF THE USE OR INABILITY TO USE THE FONT SOFTWARE OR FROM
OTHER DEALINGS IN THE FONT SOFTWARE.

Except as contained in this notice, the name of Tavmjong Bah shall not
be used in advertising or otherwise to promote the sale, use or other
dealings in this Font Software without prior written authorization
from Tavmjong Bah. For further information, contact: tavmjong @ free
. fr.

TeX Gyre DJV Math
-----------------
Fonts are (c) Bitstream (see below). DejaVu changes are in public domain.

Math extensions done by B. Jackowski, P. Strzelczyk and P. Pianowski
(on behalf of TeX users groups) are in public domain.

Letters imported from Euler Fraktur from AMSfonts are (c) American
Mathematical Society (see below).
Bitstream Vera Fonts Copyright
Copyright (c) 2003 by Bitstream, Inc. All Rights Reserved. Bitstream Vera
is a trademark of Bitstream, Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy
of the fonts accompanying this license (“Fonts”) and associated
documentation
files (the “Font Software”), to reproduce and distribute the Font Software,
including without limitation the rights to use, copy, merge, publish,
distribute,
and/or sell copies of the Font Software, and to permit persons  to whom
the Font Software is furnished to do so, subject to the following
conditions:

The above copyright and trademark notices and this permission notice
shall be
included in all copies of one or more of the Font Software typefaces.

The Font Software may be modified, altered, or added to, and in particular
the designs of glyphs or characters in the Fonts may be modified and
additional
glyphs or characters may be added to the Fonts, only if the fonts are
renamed
to names not containing either the words “Bitstream” or the word “Vera”.

This License becomes null and void to the extent applicable to Fonts or
Font Software
that has been modified and is distributed under the “Bitstream Vera”
names.

The Font Software may be sold as part of a larger software package but
no copy
of one or more of the Font Software typefaces may be sold by itself.

THE FONT SOFTWARE IS PROVIDED “AS IS”, WITHOUT WARRANTY OF ANY KIND, EXPRESS
OR IMPLIED, INCLUDING BUT NOT LIMITED TO ANY WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF COPYRIGHT, PATENT,
TRADEMARK, OR OTHER RIGHT. IN NO EVENT SHALL BITSTREAM OR THE GNOME
FOUNDATION
BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, INCLUDING ANY GENERAL,
SPECIAL, INDIRECT, INCIDENTAL, OR CONSEQUENTIAL DAMAGES, WHETHER IN AN
ACTION
OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF THE USE OR
INABILITY TO USE
THE FONT SOFTWARE OR FROM OTHER DEALINGS IN THE FONT SOFTWARE.
Except as contained in this notice, the names of GNOME, the GNOME
Foundation,
and Bitstream Inc., shall not be used in advertising or otherwise to promote
the sale, use or other dealings in this Font Software without prior written
authorization from the GNOME Foundation or Bitstream Inc., respectively.
For further information, contact: fonts at gnome dot org.

AMSFonts (v. 2.2) copyright

The PostScript Type 1 implementation of the AMSFonts produced by and
previously distributed by Blue Sky Research and Y&Y, Inc. are now freely
available for general use. This has been accomplished through the
cooperation
of a consortium of scientific publishers with Blue Sky Research and Y&Y.
Members of this consortium include:

Elsevier Science IBM Corporation Society for Industrial and Applied
Mathematics (SIAM) Springer-Verlag American Mathematical Society (AMS)

In order to assure the authenticity of these fonts, copyright will be
held by
the American Mathematical Society. This is not meant to restrict in any way
the legitimate use of the fonts, such as (but not limited to) electronic
distribution of documents containing these fonts, inclusion of these fonts
into other public domain or commercial font collections or computer
applications, use of the outline data to create derivative fonts and/or
faces, etc. However, the AMS does require that the AMS copyright notice be
removed from any derivative versions of the fonts which have been altered in
any way. In addition, to ensure the fidelity of TeX documents using Computer
Modern fonts, Professor Donald Knuth, creator of the Computer Modern faces,
has requested that any alterations which yield different font metrics be
given a different name.

$Id$
```

The QR Code generator's notice (at the head of `third_party/qrcodegen/qrcodegen.c` and `qrcodegen.h`):

```
QR Code generator library (C)

Copyright (c) Project Nayuki. (MIT License)
https://www.nayuki.io/page/qr-code-generator-library

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
the Software, and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:
- The above copyright notice and this permission notice shall be included in
  all copies or substantial portions of the Software.
- The Software is provided "as is", without warranty of any kind, express or
  implied, including but not limited to the warranties of merchantability,
  fitness for a particular purpose and noninfringement. In no event shall the
  authors or copyright holders be liable for any claim, damages or other
  liability, whether in an action of contract, tort or otherwise, arising from,
  out of or in connection with the Software or the use or other dealings in the
  Software.
```

SVOX Pico's notice, for its engine (`third_party/svox_pico/lib/NOTICE`) and its British English files on the card:

```
   Copyright (C) 2008-2009 SVOX AG, Baslerstr. 30, 8048 Zuerich, Switzerland

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.
```

The Apache License, Version 2.0, under which MediaPipe for the web and its models (on the card, given to a phone
recording a gesture), SVOX Pico, ESP-IDF and the board's drivers above are licensed (from apache.org, unchanged):

```
                                 Apache License
                           Version 2.0, January 2004
                        http://www.apache.org/licenses/

   TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION

   1. Definitions.

      "License" shall mean the terms and conditions for use, reproduction,
      and distribution as defined by Sections 1 through 9 of this document.

      "Licensor" shall mean the copyright owner or entity authorized by
      the copyright owner that is granting the License.

      "Legal Entity" shall mean the union of the acting entity and all
      other entities that control, are controlled by, or are under common
      control with that entity. For the purposes of this definition,
      "control" means (i) the power, direct or indirect, to cause the
      direction or management of such entity, whether by contract or
      otherwise, or (ii) ownership of fifty percent (50%) or more of the
      outstanding shares, or (iii) beneficial ownership of such entity.

      "You" (or "Your") shall mean an individual or Legal Entity
      exercising permissions granted by this License.

      "Source" form shall mean the preferred form for making modifications,
      including but not limited to software source code, documentation
      source, and configuration files.

      "Object" form shall mean any form resulting from mechanical
      transformation or translation of a Source form, including but
      not limited to compiled object code, generated documentation,
      and conversions to other media types.

      "Work" shall mean the work of authorship, whether in Source or
      Object form, made available under the License, as indicated by a
      copyright notice that is included in or attached to the work
      (an example is provided in the Appendix below).

      "Derivative Works" shall mean any work, whether in Source or Object
      form, that is based on (or derived from) the Work and for which the
      editorial revisions, annotations, elaborations, or other modifications
      represent, as a whole, an original work of authorship. For the purposes
      of this License, Derivative Works shall not include works that remain
      separable from, or merely link (or bind by name) to the interfaces of,
      the Work and Derivative Works thereof.

      "Contribution" shall mean any work of authorship, including
      the original version of the Work and any modifications or additions
      to that Work or Derivative Works thereof, that is intentionally
      submitted to Licensor for inclusion in the Work by the copyright owner
      or by an individual or Legal Entity authorized to submit on behalf of
      the copyright owner. For the purposes of this definition, "submitted"
      means any form of electronic, verbal, or written communication sent
      to the Licensor or its representatives, including but not limited to
      communication on electronic mailing lists, source code control systems,
      and issue tracking systems that are managed by, or on behalf of, the
      Licensor for the purpose of discussing and improving the Work, but
      excluding communication that is conspicuously marked or otherwise
      designated in writing by the copyright owner as "Not a Contribution."

      "Contributor" shall mean Licensor and any individual or Legal Entity
      on behalf of whom a Contribution has been received by Licensor and
      subsequently incorporated within the Work.

   2. Grant of Copyright License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      copyright license to reproduce, prepare Derivative Works of,
      publicly display, publicly perform, sublicense, and distribute the
      Work and such Derivative Works in Source or Object form.

   3. Grant of Patent License. Subject to the terms and conditions of
      this License, each Contributor hereby grants to You a perpetual,
      worldwide, non-exclusive, no-charge, royalty-free, irrevocable
      (except as stated in this section) patent license to make, have made,
      use, offer to sell, sell, import, and otherwise transfer the Work,
      where such license applies only to those patent claims licensable
      by such Contributor that are necessarily infringed by their
      Contribution(s) alone or by combination of their Contribution(s)
      with the Work to which such Contribution(s) was submitted. If You
      institute patent litigation against any entity (including a
      cross-claim or counterclaim in a lawsuit) alleging that the Work
      or a Contribution incorporated within the Work constitutes direct
      or contributory patent infringement, then any patent licenses
      granted to You under this License for that Work shall terminate
      as of the date such litigation is filed.

   4. Redistribution. You may reproduce and distribute copies of the
      Work or Derivative Works thereof in any medium, with or without
      modifications, and in Source or Object form, provided that You
      meet the following conditions:

      (a) You must give any other recipients of the Work or
          Derivative Works a copy of this License; and

      (b) You must cause any modified files to carry prominent notices
          stating that You changed the files; and

      (c) You must retain, in the Source form of any Derivative Works
          that You distribute, all copyright, patent, trademark, and
          attribution notices from the Source form of the Work,
          excluding those notices that do not pertain to any part of
          the Derivative Works; and

      (d) If the Work includes a "NOTICE" text file as part of its
          distribution, then any Derivative Works that You distribute must
          include a readable copy of the attribution notices contained
          within such NOTICE file, excluding those notices that do not
          pertain to any part of the Derivative Works, in at least one
          of the following places: within a NOTICE text file distributed
          as part of the Derivative Works; within the Source form or
          documentation, if provided along with the Derivative Works; or,
          within a display generated by the Derivative Works, if and
          wherever such third-party notices normally appear. The contents
          of the NOTICE file are for informational purposes only and
          do not modify the License. You may add Your own attribution
          notices within Derivative Works that You distribute, alongside
          or as an addendum to the NOTICE text from the Work, provided
          that such additional attribution notices cannot be construed
          as modifying the License.

      You may add Your own copyright statement to Your modifications and
      may provide additional or different license terms and conditions
      for use, reproduction, or distribution of Your modifications, or
      for any such Derivative Works as a whole, provided Your use,
      reproduction, and distribution of the Work otherwise complies with
      the conditions stated in this License.

   5. Submission of Contributions. Unless You explicitly state otherwise,
      any Contribution intentionally submitted for inclusion in the Work
      by You to the Licensor shall be under the terms and conditions of
      this License, without any additional terms or conditions.
      Notwithstanding the above, nothing herein shall supersede or modify
      the terms of any separate license agreement you may have executed
      with Licensor regarding such Contributions.

   6. Trademarks. This License does not grant permission to use the trade
      names, trademarks, service marks, or product names of the Licensor,
      except as required for reasonable and customary use in describing the
      origin of the Work and reproducing the content of the NOTICE file.

   7. Disclaimer of Warranty. Unless required by applicable law or
      agreed to in writing, Licensor provides the Work (and each
      Contributor provides its Contributions) on an "AS IS" BASIS,
      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or
      implied, including, without limitation, any warranties or conditions
      of TITLE, NON-INFRINGEMENT, MERCHANTABILITY, or FITNESS FOR A
      PARTICULAR PURPOSE. You are solely responsible for determining the
      appropriateness of using or redistributing the Work and assume any
      risks associated with Your exercise of permissions under this License.

   8. Limitation of Liability. In no event and under no legal theory,
      whether in tort (including negligence), contract, or otherwise,
      unless required by applicable law (such as deliberate and grossly
      negligent acts) or agreed to in writing, shall any Contributor be
      liable to You for damages, including any direct, indirect, special,
      incidental, or consequential damages of any character arising as a
      result of this License or out of the use or inability to use the
      Work (including but not limited to damages for loss of goodwill,
      work stoppage, computer failure or malfunction, or any and all
      other commercial damages or losses), even if such Contributor
      has been advised of the possibility of such damages.

   9. Accepting Warranty or Additional Liability. While redistributing
      the Work or Derivative Works thereof, You may choose to offer,
      and charge a fee for, acceptance of support, warranty, indemnity,
      or other liability obligations and/or rights consistent with this
      License. However, in accepting such obligations, You may act only
      on Your own behalf and on Your sole responsibility, not on behalf
      of any other Contributor, and only if You agree to indemnify,
      defend, and hold each Contributor harmless for any liability
      incurred by, or claims asserted against, such Contributor by reason
      of your accepting any such warranty or additional liability.

   END OF TERMS AND CONDITIONS

   APPENDIX: How to apply the Apache License to your work.

      To apply the Apache License to your work, attach the following
      boilerplate notice, with the fields enclosed by brackets "[]"
      replaced with your own identifying information. (Don't include
      the brackets!)  The text should be enclosed in the appropriate
      comment syntax for the file format. We also recommend that a
      file or class name and description of purpose be included on the
      same "printed page" as the copyright notice for easier
      identification within third-party archives.

   Copyright [yyyy] [name of copyright owner]

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.
```

The accent-folding table and the wake word's table are made from the Unicode Character Database, under this notice
(the folding table's file carries it too):

```
UNICODE LICENSE V3

COPYRIGHT AND PERMISSION NOTICE

Copyright © 1991-2023 Unicode, Inc.

NOTICE TO USER: Carefully read the following legal agreement. BY
DOWNLOADING, INSTALLING, COPYING OR OTHERWISE USING DATA FILES, AND/OR
SOFTWARE, YOU UNEQUIVOCALLY ACCEPT, AND AGREE TO BE BOUND BY, ALL OF THE
TERMS AND CONDITIONS OF THIS AGREEMENT. IF YOU DO NOT AGREE, DO NOT
DOWNLOAD, INSTALL, COPY, DISTRIBUTE OR USE THE DATA FILES OR SOFTWARE.

Permission is hereby granted, free of charge, to any person obtaining a
copy of data files and any associated documentation (the "Data Files") or
software and any associated documentation (the "Software") to deal in the
Data Files or Software without restriction, including without limitation
the rights to use, copy, modify, merge, publish, distribute, and/or sell
copies of the Data Files or Software, and to permit persons to whom the
Data Files or Software are furnished to do so, provided that either (a)
this copyright and permission notice appear with all copies of the Data
Files or Software, or (b) this copyright and permission notice appear in
associated Documentation.

THE DATA FILES AND SOFTWARE ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY
KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT OF
THIRD PARTY RIGHTS.

IN NO EVENT SHALL THE COPYRIGHT HOLDER OR HOLDERS INCLUDED IN THIS NOTICE
BE LIABLE FOR ANY CLAIM, OR ANY SPECIAL INDIRECT OR CONSEQUENTIAL DAMAGES,
OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS,
WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION,
ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THE DATA
FILES OR SOFTWARE.

Except as contained in this notice, the name of a copyright holder shall
not be used in advertising or otherwise to promote the sale, use or other
dealings in these Data Files or Software without prior written
authorization of the copyright holder.
```

## Never

GPL or LGPL code (espeak-ng among them), the Live2D Cubism SDK, anything from visio-app (EUPL-1.2), or anything
copied from proprietary firmware, source or character art.
