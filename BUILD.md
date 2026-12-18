# Folio — building from source

Folio is plain C (C99) with four pieces:

| file | what it does |
|---|---|
| `src/book.c` | EPUB (zip + OPF + nav/NCX) and .txt loading; XHTML → styled text blocks |
| `src/main.c` | line breaking, justification, pagination, library / reader / menu / contents screens |
| `src/font.c` | stb_truetype glyph cache and drawing into an 8-bit 600×800 canvas |
| `src/hyph.c` | Liang (TeX) hyphenation using hyph-utf8 patterns |
| `src/image.c` | JPEG/PNG/GIF decoding (stb_image), area-average scaling, Floyd–Steinberg dither to 16 greys |
| `src/plat_kindle.c` | Kindle backend: FBInk for e-ink refresh, evdev for buttons |
| `src/plat_sim.c` | Desktop simulator: writes each screen to a PNG, reads keys from a script |

## Simulator (any Linux/macOS with a C compiler)

    make sim
    mkdir -p out && cp -r data /tmp/folio-data
    ./build/folio-sim ~/Books /tmp/folio-data out "DOWN,OK,NEXT*3,MENU"

Keys: `NEXT PREV UP DOWN LEFT RIGHT OK MENU BACK HOME KB`, `KEY*n` repeats.

## Kindle binary

The Kindle 4 runs Linux 2.6.31, so the binary is linked **statically against musl**
(glibc refuses kernels that old). Zig is the easiest cross compiler:

    pip install ziglang
    git clone --recurse-submodules https://github.com/NiLuJe/FBInk ../deps/FBInk
    cd ../deps/FBInk && touch libi2c.built      # i2c is only needed on Kobo
    make staticlib KINDLE=1 MINIMAL=1 IMAGE=1 CROSS_TC=x \
         CC="zig cc -target arm-linux-musleabi -mcpu=cortex_a8" AR="zig ar" RANLIB="zig ranlib" STRIP=true
    cd - && make kindle          # → build/folio (static ARM EABI5, soft-float)

Test the ARM build without a Kindle (identical output to the desktop build):

    zig cc -target arm-linux-musleabi -mcpu=cortex_a8 -static -Isrc -Ithird_party \
        src/{main,font,book,hyph,image,plat_sim}.c third_party/miniz.c -lm -o build/folio-sim-arm
    qemu-arm-static build/folio-sim-arm ~/Books /tmp/folio-data out "OK,NEXT"

## Packaging

    extensions/folio/
      bin/folio  folio.sh  config.xml  menu.json  fonts/  hyph/

`folio.sh` pauses the Kindle UI (`killall -STOP cvm`), runs Folio, then resumes it.

## Licence

Folio links FBInk (GPLv3), so the combined binary is GPLv3. Literata is SIL OFL;
stb_truetype is public domain; miniz is MIT; hyphenation patterns are from hyph-utf8.
