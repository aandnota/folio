# Folio build
#   make sim     -> build/folio-sim (desktop simulator, writes PNG frames)
#   make kindle  -> build/folio (static ARM binary for the Kindle 4)
#
# Kindle build needs: zig (pip install ziglang) and a static FBInk built with
#   make -C $(FBINK) staticlib KINDLE=1 MINIMAL=1 IMAGE=1 CC="zig cc -target arm-linux-musleabi -mcpu=cortex_a8" ...

SRC      := src/main.c src/font.c src/book.c src/hyph.c src/image.c
INC      := -Isrc -Ithird_party
FBINK    ?= ../deps/FBInk
ZIGCC    ?= python3 -m ziglang cc
ARMFLAGS := -target arm-linux-musleabi -mcpu=cortex_a8

all: sim kindle

build:
	mkdir -p build

build/miniz.o: third_party/miniz.c | build
	cc -O2 -c $< -o $@ -Ithird_party

sim: build/miniz.o
	cc -O2 -g -Wall -Wextra -Wno-unused-parameter $(INC) $(SRC) src/plat_sim.c build/miniz.o -lm -o build/folio-sim

kindle: | build
	$(ZIGCC) $(ARMFLAGS) -Os -static -Wall -Wno-unused-parameter $(INC) -I$(FBINK) \
		-DFBINK_FOR_KINDLE $(SRC) src/plat_kindle.c third_party/miniz.c \
		$(FBINK)/Release/libfbink.a -lm -g -o build/folio.debug
	python3 -m ziglang objcopy --strip-all build/folio.debug build/folio

clean:
	rm -rf build

.PHONY: all sim kindle clean
