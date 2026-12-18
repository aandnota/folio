// Font loading, glyph cache and basic drawing.
#include "folio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <dirent.h>

#define STB_TRUETYPE_IMPLEMENTATION

#include "stb_truetype.h"

uint8_t canvas[SCR_W * SCR_H];

typedef struct {
	unsigned char *data;
	stbtt_fontinfo info;
	int ok;
} Face;

typedef struct {
	char name[48];
	Face f[4];
	float asc, desc;  // in em units (fraction of em)
} Family;

#define MAX_FAM 8
static Family fams[MAX_FAM];
static int nfams;

static unsigned char *slurp(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	unsigned char *d = malloc((size_t)n + 1);
	if (d && fread(d, 1, (size_t)n, f) != (size_t)n) { free(d); d = NULL; }
	fclose(f);
	if (d && len) *len = (size_t)n;
	return d;
}

static unsigned rd16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }
static unsigned long rd32(const unsigned char *p)
{
	return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}

// Reject anything that isn't a well-formed single TrueType/OpenType font
// (e.g. macOS "._Name.ttf" AppleDouble files) before stb_truetype touches it.
static int valid_font(const unsigned char *d, size_t len)
{
	if (len < 12) return 0;
	unsigned long tag = rd32(d);
	if (tag != 0x00010000ul && tag != 0x4F54544Ful /* OTTO */ && tag != 0x74727565ul /* true */) return 0;
	unsigned n = rd16(d + 4);
	if (n == 0 || 12 + (size_t)n * 16 > len) return 0;
	for (unsigned i = 0; i < n; i++) {
		const unsigned char *t = d + 12 + i * 16;
		unsigned long off = rd32(t + 8), sz = rd32(t + 12);
		if (off > len || sz > len - off) return 0;
	}
	return 1;
}

static int load_face(Face *fc, const char *path)
{
	size_t len = 0;
	fc->data = slurp(path, &len);
	if (!fc->data) return 0;
	if (!valid_font(fc->data, len)) {
		fprintf(stderr, "folio: skipping invalid font %s\n", path);
		free(fc->data);
		fc->data = NULL;
		return 0;
	}
	if (!stbtt_InitFont(&fc->info, fc->data, stbtt_GetFontOffsetForIndex(fc->data, 0))) {
		free(fc->data);
		fc->data = NULL;
		return 0;
	}
	fc->ok = 1;
	return 1;
}

static int fam_cmp(const void *a, const void *b)
{
	return strcmp(((const Family *)a)->name, ((const Family *)b)->name);
}

// A family is any "<Name>-Regular.ttf" (or .otf) in dir; Italic/Bold/BoldItalic are optional.
int fonts_scan(const char *dir)
{
	DIR *d = opendir(dir);
	if (!d) return 0;
	struct dirent *e;
	while ((e = readdir(d)) && nfams < MAX_FAM) {
		if (e->d_name[0] == '.') continue;  // hidden files, macOS "._" metadata
		const char *p = strstr(e->d_name, "-Regular.");
		if (!p) continue;
		const char *ext = p + 9;
		if (strcmp(ext, "ttf") && strcmp(ext, "otf")) continue;
		Family *F = &fams[nfams];
		memset(F, 0, sizeof *F);
		size_t nl = (size_t)(p - e->d_name);
		if (nl >= sizeof F->name) nl = sizeof F->name - 1;
		memcpy(F->name, e->d_name, nl);
		F->name[nl] = 0;
		static const char *suffix[4] = { "Regular", "Italic", "Bold", "BoldItalic" };
		char path[1024];
		for (int s = 0; s < 4; s++) {
			snprintf(path, sizeof path, "%s/%s-%s.%s", dir, F->name, suffix[s], ext);
			load_face(&F->f[s], path);
		}
		if (!F->f[0].ok) continue;
		for (int s = 1; s < 4; s++)
			if (!F->f[s].ok) F->f[s] = (s == 3 && F->f[2].ok) ? F->f[2] : F->f[s == 3 && F->f[1].ok ? 1 : 0];
		int a, de, lg;
		stbtt_GetFontVMetrics(&F->f[0].info, &a, &de, &lg);
		float em = stbtt_ScaleForMappingEmToPixels(&F->f[0].info, 1.0f);
		F->asc = (float)a * em;
		F->desc = (float)de * em;
		nfams++;
	}
	closedir(d);
	qsort(fams, (size_t)nfams, sizeof fams[0], fam_cmp);
	return nfams;
}

int fonts_count(void) { return nfams; }
const char *font_name(int fam) { return (fam >= 0 && fam < nfams) ? fams[fam].name : "?"; }

static Face *face(int fam, int st)
{
	if (fam < 0 || fam >= nfams) fam = 0;
	return &fams[fam].f[st & 3];
}

float font_ascent(int fam, float px) { return fams[fam].asc * px; }
float font_descent(int fam, float px) { return fams[fam].desc * px; }

int font_has(int fam, int st, uint32_t cp)
{
	return stbtt_FindGlyphIndex(&face(fam, st)->info, (int)cp) != 0;
}

// --------------------------------------------------------------- glyph cache
typedef struct {
	int fid, px10;
	uint32_t cp;
	int used;
	short w, h, xo, yo;
	float adv;
	int gi;
	uint8_t *bmp;
} Glyph;

#define GC_SIZE 4096
static Glyph gcache[GC_SIZE];
static int gcount;

static void gc_flush(void)
{
	for (int i = 0; i < GC_SIZE; i++) {
		free(gcache[i].bmp);
		gcache[i].bmp = NULL;
		gcache[i].used = 0;
	}
	gcount = 0;
}

static void glyph_render(Glyph *g, int fam, int st, float px)
{
	Face *F = face(fam, st);
	if (!stbtt_FindGlyphIndex(&F->info, (int)g->cp) && st) F = face(fam, 0);
	float sc = stbtt_ScaleForMappingEmToPixels(&F->info, px);
	int w = 0, hh = 0, xo = 0, yo = 0;
	uint8_t *b = stbtt_GetGlyphBitmap(&F->info, sc, sc, g->gi, &w, &hh, &xo, &yo);
	if (b) {
		// e-ink renders thin; firm up the mid-tones a little
		static uint8_t lut[256];
		static int lut_ok;
		if (!lut_ok) {
			for (int i = 0; i < 256; i++) lut[i] = (uint8_t)(255.f * powf(i / 255.f, 0.80f) + 0.5f);
			lut_ok = 1;
		}
		for (int i = 0; i < w * hh; i++) b[i] = lut[b[i]];
	}
	g->bmp = b;
	g->w = (short)w;
	g->h = (short)hh;
	g->xo = (short)xo;
	g->yo = (short)yo;
}

static Glyph *glyph(int fam, int st, float px, uint32_t cp, int want_bmp)
{
	int fid = fam * 4 + (st & 3);
	int px10 = (int)lrintf(px * 10.f);
	uint32_t h = (cp * 2654435761u) ^ (uint32_t)(fid * 40503) ^ (uint32_t)(px10 * 97);
	unsigned idx = h & (GC_SIZE - 1);
	Glyph *g = NULL;
	for (;;) {
		g = &gcache[idx];
		if (!g->used) break;
		if (g->cp == cp && g->fid == fid && g->px10 == px10) {
			if (want_bmp && g->w < 0) glyph_render(g, fam, st, px);
			return g;
		}
		idx = (idx + 1) & (GC_SIZE - 1);
	}
	if (gcount > GC_SIZE * 3 / 4) {
		gc_flush();
		return glyph(fam, st, px, cp, want_bmp);
	}
	Face *F = face(fam, st);
	int gi = stbtt_FindGlyphIndex(&F->info, (int)cp);
	if (!gi && st) {
		F = face(fam, 0);
		gi = stbtt_FindGlyphIndex(&F->info, (int)cp);
	}
	float sc = stbtt_ScaleForMappingEmToPixels(&F->info, px);
	int aw, lsb;
	stbtt_GetGlyphHMetrics(&F->info, gi, &aw, &lsb);
	g->used = 1;
	g->fid = fid;
	g->px10 = px10;
	g->cp = cp;
	g->gi = gi;
	g->adv = (float)aw * sc;
	g->bmp = NULL;
	g->w = -1;
	gcount++;
	if (want_bmp) glyph_render(g, fam, st, px);
	return g;
}

float font_adv(int fam, int st, float px, uint32_t cp)
{
	return glyph(fam, st, px, cp, 0)->adv;
}

float font_kern(int fam, int st, float px, uint32_t a, uint32_t b)
{
	Face *F = face(fam, st);
	int k = stbtt_GetCodepointKernAdvance(&F->info, (int)a, (int)b);
	if (!k) return 0;
	return (float)k * stbtt_ScaleForMappingEmToPixels(&F->info, px);
}

void font_draw(int fam, int st, float px, uint32_t cp, int x, int baseline, uint8_t gray)
{
	Glyph *g = glyph(fam, st, px, cp, 1);
	if (!g->bmp) return;
	int x0 = x + g->xo, y0 = baseline + g->yo;
	for (int j = 0; j < g->h; j++) {
		int y = y0 + j;
		if (y < 0 || y >= SCR_H) continue;
		const uint8_t *src = g->bmp + j * g->w;
		uint8_t *dst = canvas + y * SCR_W;
		for (int i = 0; i < g->w; i++) {
			int xx = x0 + i;
			if (xx < 0 || xx >= SCR_W) continue;
			int c = src[i];
			if (!c) continue;
			int d = dst[xx];
			dst[xx] = (uint8_t)((d * (255 - c) + gray * c + 127) / 255);
		}
	}
}

// --------------------------------------------------------------- drawing
void gfx_clear(uint8_t v) { memset(canvas, v, sizeof canvas); }

void gfx_fill(int x, int y, int w, int h, uint8_t v)
{
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > SCR_W) w = SCR_W - x;
	if (y + h > SCR_H) h = SCR_H - y;
	for (int j = 0; j < h; j++) memset(canvas + (y + j) * SCR_W + x, v, (size_t)(w > 0 ? w : 0));
}

uint32_t utf8_next(const char **pp)
{
	const unsigned char *p = (const unsigned char *)*pp;
	uint32_t c = *p++;
	if (c >= 0xF0 && p[0] && p[1] && p[2]) {
		c = ((c & 7) << 18) | ((uint32_t)(p[0] & 63) << 12) | ((uint32_t)(p[1] & 63) << 6) | (p[2] & 63);
		p += 3;
	} else if (c >= 0xE0 && p[0] && p[1]) {
		c = ((c & 15) << 12) | ((uint32_t)(p[0] & 63) << 6) | (p[1] & 63);
		p += 2;
	} else if (c >= 0xC0 && p[0]) {
		c = ((c & 31) << 6) | (p[0] & 63);
		p += 1;
	}
	*pp = (const char *)p;
	return c;
}

float gfx_text_w(int fam, int st, float px, const char *s, float tracking)
{
	float w = 0;
	uint32_t prev = 0;
	while (*s) {
		uint32_t c = utf8_next(&s);
		if (prev) w += font_kern(fam, st, px, prev, c) + tracking;
		w += font_adv(fam, st, px, c);
		prev = c;
	}
	return w;
}

float gfx_text(int fam, int st, float px, float x, int baseline, uint8_t gray, const char *s, float tracking)
{
	uint32_t prev = 0;
	while (*s) {
		uint32_t c = utf8_next(&s);
		if (prev) x += font_kern(fam, st, px, prev, c) + tracking;
		font_draw(fam, st, px, c, (int)lrintf(x), baseline, gray);
		x += font_adv(fam, st, px, c);
		prev = c;
	}
	return x;
}

// Draw text, truncating with an ellipsis if wider than maxw.
void gfx_text_fit(int fam, int st, float px, float x, int baseline, uint8_t gray, const char *s, float maxw)
{
	if (gfx_text_w(fam, st, px, s, 0) <= maxw) {
		gfx_text(fam, st, px, x, baseline, gray, s, 0);
		return;
	}
	float ell = font_adv(fam, st, px, 0x2026);
	float w = 0;
	uint32_t prev = 0;
	const char *p = s;
	while (*p) {
		const char *q = p;
		uint32_t c = utf8_next(&q);
		float a = font_adv(fam, st, px, c) + (prev ? font_kern(fam, st, px, prev, c) : 0);
		if (w + a + ell > maxw) break;
		font_draw(fam, st, px, c, (int)lrintf(x + w + (prev ? font_kern(fam, st, px, prev, c) : 0)), baseline, gray);
		w += a;
		prev = c;
		p = q;
	}
	font_draw(fam, st, px, 0x2026, (int)lrintf(x + w), baseline, gray);
}
