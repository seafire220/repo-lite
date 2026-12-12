# Licences: what Lite's firmware and tools use

Every third-party part, its licence, and what the licence asks of us. The firmware's notices (this list and the
licence texts) ship with the device, as Standard's do (its docs/34-licences.md); the settings page shows them (`/licences`).

## In the firmware (on the device)

| Part | Licence | What it asks |
|---|---|---|
| ESP-IDF (Espressif's framework: FreeRTOS, drivers, networking, its web server for the settings page, TLS) | Apache-2.0 (FreeRTOS: MIT; lwIP: BSD-3-Clause; mbedTLS: Apache-2.0) | Keep the notices; state changes to its files (we make none) |
| Waveshare's board package for the 7B (`waveshare/esp32_p4_wifi6_touch_lcd_7b`) | Apache-2.0 | Keep the notices |
| The screen's driver (`espressif/esp_lcd_ek79007`) | Apache-2.0 | Keep the notices |
| The touch driver (`espressif/esp_lcd_touch_gt911`) | Apache-2.0 | Keep the notices |
| LVGL, and Espressif's adapter for it (`lvgl/lvgl`, `espressif/esp_lvgl_adapter`) | MIT, Apache-2.0 | Keep the notices |
| The sound driver (`espressif/esp_codec_dev`) | Espressif's modified MIT | Use it only with Espressif chips (Lite's board is one); keep its notice |
| BabyTalk's speech-to-text engine (`third_party/babytalk/`: its inference runtime, front end and decoding) | MIT (Thomas Lackner); parts of its runtime adapted from Espressif's ESP-DL (MIT) | Keep the notice |
| miniz (`third_party/miniz/`: the zip reader and inflate that open character files, and the compressor for backups) | MIT (Rich Geldreich, RAD Game Tools, Valve Software) | Keep the notice |
| The time zone tables (`third_party/tzdata/`: `zone1970.tab` and `zone.tab` from IANA's time zone database) | Public domain | Nothing |
| stb_truetype (`third_party/stb_truetype/`: the font rasteriser for the words over the character) | MIT (Sean Barrett), or the public domain | Keep the notice |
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
| The speech model for listening on the board (`citrinet256_noisy_int8.mmrt`): BabyTalk's conversion and fine-tuning of NVIDIA's `stt_en_citrinet_256_ls` | CC-BY-4.0 | Credit: "derived from stt_en_citrinet_256_ls by NVIDIA, licensed CC-BY-4.0; converted and fine-tuned by BabyTalk", shown with the device's notices |

## Only on a computer (never in the firmware)

| Part | Licence | Where |
|---|---|---|
| stb_image, stb_image_write | MIT (or public domain) | `host/` (the Linux runner and tests) |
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
