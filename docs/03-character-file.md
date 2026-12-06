# Lite's character file

What Character Studio Lite makes and the Lite device reads: a zip file, like Standard's `.char`, but for Lite only.
Character Studio Lite names it `NAME-lite.char`. `studio/lite_package.py` writes and checks it.

| File | What |
|---|---|
| `manifest.json` | `"format": 1`, `"for": "lite"`, the character's `id` (lower-case letters, digits and dashes), `name`, `kind` (`"puppet"`), `author`, `licence`, `created`, `capabilities`, and what it was `made_from` (a picture, an Inochi2D puppet, a Standard character) |
| `persona.md` | Who the character is, as Standard's |
| `voice.json` | Nothing secret: the voice is chosen on the device |
| `behaviour.json` | Its emotions and how lively it is, as Standard's |
| `preview.png` | A picture for menus (optional: from a picture or a Standard character) |
| `visual/lite.lpup` | The puppet (`docs/02-puppet-format.md`) |
| `visual/puppet.map.json` | Its movement settings, as Standard's (optional): which of its settings each of the stage's controls moves, and how far. Every setting named must be the puppet's |
| `ui/background.jpg` (or `.png`) | The picture behind it (optional), at most 1280 pixels on its longer side: the board reads it whole into memory. Character Studio Lite makes it so from any picture (`--background`), and from a Standard character's own |
| `studio/report.json` | How it was made (optional) |

Nothing else may be in it, and everything is checked when it is written and when it is read: names and sizes, a
manifest for Lite, JSON and text that read, nothing that looks like an API key (Standard's own patterns), and the
puppet's header. Each file's compression is limited, against zip bombs.

The two tiers' files are kept apart on purpose (decision L-008): a Standard device refuses a Lite character (it
holds a file Standard does not use), and the Lite device refuses a Standard one, with the advice to convert it with
Character Studio Lite, which keeps its personality and choices.
