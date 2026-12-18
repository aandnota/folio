# Folio

A small, good-looking EPUB reader for the jailbroken **Kindle 4 (non-touch)**.

Folio is a single static C binary that takes over the e-ink screen while you read and hands it
back to the Kindle when you leave. You start it from KUAL.

![Library, reading, settings and contents screens](docs/preview.png)

- Literata typeface, justified text, TeX hyphenation, typographer's quotes
- Cover pages and illustrations (JPEG, PNG, GIF), scaled and dithered to the Kindle's 16 greys
- Library with a "Continue reading" card; your place is remembered in every book
- Table of contents, plus settings for text size, line spacing, margins, alignment, hyphenation,
  typeface and refresh rate
- Reads `.epub` and `.txt` from `/mnt/us/documents` (subfolders included)

## Install

1. Build the binary (or grab a release), then copy `extensions/folio/` to the root of the Kindle drive:

   ```
   extensions/folio/
     bin/folio  folio.sh  config.xml  menu.json  fonts/  hyph/
   ```

   The files come from `kual/`, `data/fonts`, `data/hyph`, and `build/folio`.
2. Put books in `documents/`.
3. In KUAL, choose **Folio → Start Folio**.

See [`kual/README.txt`](kual/README.txt) for button controls and notes.

## Build

See [BUILD.md](BUILD.md). In short:

```sh
make sim       # desktop simulator: renders each screen to PNG
make kindle    # static ARM (musl) binary, needs zig + FBInk
```

## Status

0.2 adds cover pages and inline illustrations. Startup steps and any crash location are
logged to `extensions/folio/folio.log`.

## Licence

GPLv3, because Folio statically links [FBInk](https://github.com/NiLuJe/FBInk), which is GPLv3.
Bundled: Literata (SIL OFL, `data/fonts/OFL.txt`), stb_truetype, stb_image and stb_image_write (public domain),
miniz (MIT), and hyph-utf8 English hyphenation patterns.
