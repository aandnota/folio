// Image decoding (JPEG / PNG / GIF), scaling and 16-grey dithering for e-ink.
#include "folio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS 8192
#include "stb_image.h"

// Images above this many pixels are refused (decoding needs ~2 bytes/pixel).
#define MAX_PIXELS (6000L * 6000L)

typedef struct {
	char key[600];
	int w, h;
	uint8_t *px;
	unsigned long used;
} Slot;

static Slot cache[3];
static unsigned long tick;

void img_cache_clear(void)
{
	for (int i = 0; i < 3; i++) {
		free(cache[i].px);
		memset(&cache[i], 0, sizeof cache[i]);
	}
}

int img_probe(Book *b, const char *path, int *w, int *h)
{
	size_t n = 0;
	unsigned char *d = book_read_file(b, path, &n);
	if (!d) return 0;
	int c = 0;
	int ok = stbi_info_from_memory(d, (int)n, w, h, &c);
	free(d);
	if (ok && ((long)*w * *h > MAX_PIXELS || *w <= 0 || *h <= 0)) ok = 0;
	return ok;
}

// Area-average downscale (or bilinear upscale) of a grey image.
static uint8_t *resize(const uint8_t *src, int sw, int sh, int dw, int dh)
{
	uint8_t *out = malloc((size_t)dw * dh);
	if (!out) return NULL;
	if (dw >= sw || dh >= sh) {
		// bilinear
		for (int y = 0; y < dh; y++) {
			float fy = (y + 0.5f) * sh / dh - 0.5f;
			if (fy < 0) fy = 0;
			int y0 = (int)fy, y1 = y0 + 1 < sh ? y0 + 1 : y0;
			float ty = fy - y0;
			for (int x = 0; x < dw; x++) {
				float fx = (x + 0.5f) * sw / dw - 0.5f;
				if (fx < 0) fx = 0;
				int x0 = (int)fx, x1 = x0 + 1 < sw ? x0 + 1 : x0;
				float tx = fx - x0;
				float a = src[y0 * sw + x0] * (1 - tx) + src[y0 * sw + x1] * tx;
				float b = src[y1 * sw + x0] * (1 - tx) + src[y1 * sw + x1] * tx;
				out[y * dw + x] = (uint8_t)(a * (1 - ty) + b * ty + 0.5f);
			}
		}
		return out;
	}
	// box filter: each output pixel averages its source rectangle
	int *xs = malloc(sizeof(int) * (size_t)(dw + 1));
	for (int x = 0; x <= dw; x++) xs[x] = (int)((long)x * sw / dw);
	uint32_t *row = malloc(sizeof(uint32_t) * (size_t)dw);
	for (int y = 0; y < dh; y++) {
		int y0 = (int)((long)y * sh / dh), y1 = (int)((long)(y + 1) * sh / dh);
		if (y1 <= y0) y1 = y0 + 1;
		memset(row, 0, sizeof(uint32_t) * (size_t)dw);
		for (int sy = y0; sy < y1; sy++) {
			const uint8_t *s = src + (size_t)sy * sw;
			for (int x = 0; x < dw; x++) {
				uint32_t acc = 0;
				for (int sx = xs[x]; sx < xs[x + 1]; sx++) acc += s[sx];
				row[x] += acc;
			}
		}
		for (int x = 0; x < dw; x++) {
			int n = (xs[x + 1] - xs[x]) * (y1 - y0);
			out[y * dw + x] = (uint8_t)(n ? (row[x] + n / 2) / n : 255);
		}
	}
	free(row);
	free(xs);
	return out;
}

// Floyd–Steinberg to the Kindle's 16 grey levels (0, 17, 34 … 255).
static void dither16(uint8_t *px, int w, int h)
{
	int *err = calloc((size_t)(w + 2) * 2, sizeof(int));
	int *cur = err + 1, *nxt = err + (w + 2) + 1;
	for (int y = 0; y < h; y++) {
		memset(nxt - 1, 0, sizeof(int) * (size_t)(w + 2));
		for (int x = 0; x < w; x++) {
			int v = px[y * w + x] + cur[x] / 16;
			if (v < 0) v = 0;
			if (v > 255) v = 255;
			int q = ((v + 8) / 17) * 17;
			if (q > 255) q = 255;
			px[y * w + x] = (uint8_t)q;
			int e = v - q;
			cur[x + 1] += e * 7;
			nxt[x - 1] += e * 3;
			nxt[x] += e * 5;
			nxt[x + 1] += e * 1;
		}
		int *t = cur;
		cur = nxt;
		nxt = t;
	}
	free(err);
}

static uint8_t *render(Book *b, const char *path, int dw, int dh)
{
	size_t n = 0;
	unsigned char *d = book_read_file(b, path, &n);
	if (!d) return NULL;
	int w = 0, h = 0, c = 0;
	if (!stbi_info_from_memory(d, (int)n, &w, &h, &c) || (long)w * h > MAX_PIXELS) {
		free(d);
		return NULL;
	}
	unsigned char *src = stbi_load_from_memory(d, (int)n, &w, &h, &c, 2);  // grey + alpha
	free(d);
	if (!src) {
		fprintf(stderr, "folio: can't decode %s: %s\n", path, stbi_failure_reason());
		return NULL;
	}
	// flatten transparency onto white paper
	uint8_t *g = malloc((size_t)w * h);
	if (!g) { stbi_image_free(src); return NULL; }
	for (long i = 0; i < (long)w * h; i++) {
		int a = src[2 * i + 1];
		g[i] = (uint8_t)((src[2 * i] * a + 255 * (255 - a) + 127) / 255);
	}
	stbi_image_free(src);
	uint8_t *out = resize(g, w, h, dw, dh);
	free(g);
	if (out) dither16(out, dw, dh);
	return out;
}

int img_draw(Book *b, const char *path, int x, int y, int dw, int dh)
{
	if (dw <= 0 || dh <= 0) return 0;
	char key[600];
	snprintf(key, sizeof key, "%s#%dx%d", path, dw, dh);
	Slot *s = NULL;
	for (int i = 0; i < 3; i++)
		if (cache[i].px && !strcmp(cache[i].key, key)) s = &cache[i];
	if (!s) {
		stage("decode image", path);
		uint8_t *px = render(b, path, dw, dh);
		if (!px) return 0;
		s = &cache[0];
		for (int i = 1; i < 3; i++)
			if (cache[i].used < s->used) s = &cache[i];
		free(s->px);
		snprintf(s->key, sizeof s->key, "%s", key);
		s->w = dw;
		s->h = dh;
		s->px = px;
	}
	s->used = ++tick;
	for (int j = 0; j < dh; j++) {
		int yy = y + j;
		if (yy < 0 || yy >= SCR_H) continue;
		int x0 = x < 0 ? -x : 0, x1 = x + dw > SCR_W ? SCR_W - x : dw;
		if (x1 > x0) memcpy(canvas + yy * SCR_W + x + x0, s->px + j * dw + x0, (size_t)(x1 - x0));
	}
	return 1;
}
