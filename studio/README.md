# Character Studio Lite

Lite's own version of Character Studio: it makes characters for the Lite device. Standard's Character Studio (in
the main project) is not changed by it.

```bash
python3 studio/make_lite_character.py picture.png --name "Aria" --labels picture.npz
```

The input may be:

- **a picture** (`.png`, `.jpg`, `.webp`): Character Studio's own steps make it a rigged puppet, exactly as for
  Standard (parts found with the See-through model, or labels saved earlier with `--labels`; layers cut; rigged;
  head and mouth refined), then Lite's exporter stores it for the chip. Needs what Standard's Character Studio needs
  (`shared/studio/requirements.txt`, the rigger and, without `--labels`, the part-finding model);
- **an Inochi2D puppet** (`.inp` or `.inx`) someone rigged themselves (in Inochi Creator, for instance): settings
  with one axis or two, masks, blend modes, tints, composites and settings that change the drawing order are
  kept, and played as Standard plays them. What Standard cannot play (mesh groups, for instance) is refused with
  Standard's own reason; what Standard leaves out (cubic interpolation, masks on a composite's own parts) is left
  out and listed as a note;
- **a character Standard's Character Studio made** (`.char`): its puppet, personality and choices are kept.

It writes `aria-lite.char`, Lite's character file (`docs/03-character-file.md`), with the puppet in Lite's format
(`docs/02-puppet-format.md`): the same character, moving the same way as on Standard, within a few thousandths of
a pixel (checked every time). `--exact` keeps every picture in 32 bits instead of 256 colours or 16 bits.

**Sending it to the device.** `--send ADDRESS` then sends it to the device at that address, as Character Studio's
"Send to device" does: it logs in to the device's settings page (the password is asked for, or read from
`LITE_DEVICE_PASSWORD`, and never kept) and hands it the file, which the device checks and installs, replacing one
of the same name (its memories and choices kept). A character made earlier goes the same way:

```bash
python3 studio/send_to_device.py aria-lite.char 192.168.1.20
```

The settings page's Characters tab takes the file too.

| File | What |
|---|---|
| `make_lite_character.py` | The command: picture, puppet or character in, Lite's character file out |
| `inochi.py` | Lite's reader of any Inochi2D puppet: Standard's renderer's rules, written out, and what it refuses or leaves out |
| `lite_export.py` | Lite's puppet exporter, and the reference for how Lite works a puppet out (`LitePuppet`, `Physics`) |
| `lite_package.py` | Lite's character file: written and checked |
| `send_to_device.py` | A character sent to the device, as Character Studio's "Send to device" does (only Python's own library) |
| `lite_fixture.py` | The made-up test character in `fixtures/` (drawn from plain shapes: nobody's art) |
| `lite_fixture_rig.py` | The made-up hand-rigged test character in `fixtures/rig/`: everything people's own puppets use |
| `test_*.py` | The tests, run on every push by the **Character Studio Lite** check |
