// Desktop simulator: renders frames to PNG and reads keys from a script.
// usage: folio-sim <docs_dir> <data_dir> <out_dir> "OK,NEXT,NEXT,MENU,..."
#include "folio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

static char docs[1024], data[1024], out[1024];
static char *script, *cursor;
static int frame;

int plat_init(int argc, char **argv)
{
	if (argc < 5) {
		fprintf(stderr, "usage: %s docs data out keys\n", argv[0]);
		return 0;
	}
	snprintf(docs, sizeof docs, "%s", argv[1]);
	snprintf(data, sizeof data, "%s", argv[2]);
	snprintf(out, sizeof out, "%s", argv[3]);
	script = strdup(argv[4]);
	cursor = script;
	return 1;
}

void plat_present(int x, int y, int w, int h, int flash)
{
	char p[1200];
	snprintf(p, sizeof p, "%s/frame_%03d.png", out, frame++);
	stbi_write_png(p, SCR_W, SCR_H, 1, canvas, SCR_W);
	printf("frame %d%s region %d,%d %dx%d\n", frame - 1, flash ? " FLASH" : "", x, y, w, h);
}

int plat_wait_key(void)
{
	static const struct { const char *n; int k; } map[] = {
		{ "NEXT", K_NEXT }, { "PREV", K_PREV }, { "UP", K_UP }, { "DOWN", K_DOWN }, { "LEFT", K_LEFT },
		{ "RIGHT", K_RIGHT }, { "OK", K_OK }, { "MENU", K_MENU }, { "BACK", K_BACK }, { "HOME", K_HOME },
		{ "KB", K_KB },
	};
	while (cursor && *cursor) {
		char *e = strchr(cursor, ',');
		size_t n = e ? (size_t)(e - cursor) : strlen(cursor);
		char tok[32];
		if (n >= sizeof tok) n = sizeof tok - 1;
		memcpy(tok, cursor, n);
		tok[n] = 0;
		cursor = e ? e + 1 : NULL;
		// "NEXT*5" repeats
		int rep = 1;
		char *star = strchr(tok, '*');
		if (star) { *star = 0; rep = atoi(star + 1); }
		for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
			if (!strcmp(tok, map[i].n)) {
				if (rep > 1) {
					// push back remaining repeats
					static char buf[4096];
					snprintf(buf, sizeof buf, "%s*%d%s%s", tok, rep - 1, cursor ? "," : "", cursor ? cursor : "");
					free(script);
					script = strdup(buf);
					cursor = script;
				}
				return map[i].k;
			}
	}
	return K_QUIT;
}

void plat_exit(void) { free(script); }
const char *plat_docs_dir(void) { return docs; }
const char *plat_data_dir(void) { return data; }
int plat_battery(void) { return 87; }
