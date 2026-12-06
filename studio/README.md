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
- **an Inochi2D puppet** (`.inp` or `.inx`) someone rigged themselves;
- **a character Standard's Character Studio made** (`.char`): its puppet, personality and choices are kept.

It writes `aria-lite.char`, Lite's character file (`docs/03-character-file.md`), with the puppet in Lite's format
(`docs/02-puppet-format.md`): the same character, moving the same way as on Standard, within a few thousandths of
a pixel (checked every time). `--exact` keeps every picture in 32 bits instead of 256 colours or 16 bits.

| File | What |
|---|---|
| `make_lite_character.py` | The command: picture, puppet or character in, Lite's character file out |
| `lite_export.py` | Lite's puppet exporter, and the reference for how Lite works a puppet out (`LitePuppet`, `Physics`) |
| `lite_package.py` | Lite's character file: written and checked |
| `lite_fixture.py` | The made-up test character in `fixtures/` (drawn from plain shapes: nobody's art) |
| `test_*.py` | The tests, run on every push by the **Character Studio Lite** check |
