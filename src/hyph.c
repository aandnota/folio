// Liang/TeX hyphenation using the standard hyph-utf8 pattern files.
#include "folio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct HNode {
	struct HNode *next;
	char *key;
	uint8_t *val;  // len(key)+1 digits
} HNode;

#define HBUCKETS 8192
static HNode *pat[HBUCKETS];
static HNode *exc[1024];
static int loaded;

static unsigned hstr(const char *s, int n)
{
	unsigned h = 2166136261u;
	for (int i = 0; i < n; i++) h = (h ^ (unsigned char)s[i]) * 16777619u;
	return h;
}

static void put(HNode **tab, unsigned nb, const char *key, int kl, const uint8_t *val, int vl)
{
	HNode *n = malloc(sizeof *n);
	n->key = malloc((size_t)kl + 1);
	memcpy(n->key, key, (size_t)kl);
	n->key[kl] = 0;
	n->val = malloc((size_t)vl);
	memcpy(n->val, val, (size_t)vl);
	unsigned b = hstr(key, kl) % nb;
	n->next = tab[b];
	tab[b] = n;
}

static HNode *get(HNode **tab, unsigned nb, const char *key, int kl)
{
	for (HNode *n = tab[hstr(key, kl) % nb]; n; n = n->next)
		if ((int)strlen(n->key) == kl && !memcmp(n->key, key, (size_t)kl)) return n;
	return NULL;
}

static char *slurp_txt(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char *d = malloc((size_t)n + 1);
	if (fread(d, 1, (size_t)n, f) != (size_t)n) n = 0;
	d[n] = 0;
	fclose(f);
	return d;
}

int hyph_load(const char *patfile, const char *excfile)
{
	char *t = slurp_txt(patfile);
	if (!t) return 0;
	char *p = t;
	while (*p) {
		while (*p && (unsigned char)*p <= ' ') p++;
		if (!*p) break;
		char key[64];
		uint8_t val[65];
		int kl = 0;
		memset(val, 0, sizeof val);
		while (*p && (unsigned char)*p > ' ') {
			if (*p >= '0' && *p <= '9') {
				if (kl < 64) val[kl] = (uint8_t)(*p - '0');
			} else if (kl < 63) {
				key[kl++] = *p;
			}
			p++;
		}
		if (kl) put(pat, HBUCKETS, key, kl, val, kl + 1);
	}
	free(t);
	if (excfile && (t = slurp_txt(excfile))) {
		p = t;
		while (*p) {
			while (*p && (unsigned char)*p <= ' ') p++;
			if (!*p) break;
			char key[64];
			uint8_t val[65];
			int kl = 0;
			memset(val, 0, sizeof val);
			while (*p && (unsigned char)*p > ' ') {
				if (*p == '-') {
					if (kl < 64) val[kl] = 1;
				} else if (kl < 63) {
					key[kl++] = *p;
				}
				p++;
			}
			if (kl) put(exc, 1024, key, kl, val, kl + 1);
		}
		free(t);
	}
	loaded = 1;
	return 1;
}

int hyph_ready(void) { return loaded; }

#define LEFTMIN 2
#define RIGHTMIN 3

void hyph_word(const char *word, int n, uint8_t *out)
{
	memset(out, 0, (size_t)n + 1);
	if (!loaded || n < LEFTMIN + RIGHTMIN || n > 60) return;
	HNode *e = get(exc, 1024, word, n);
	if (e) {
		for (int i = 1; i < n; i++) out[i] = e->val[i];
		return;
	}
	char w[64];
	uint8_t pts[64];
	int wl = n + 2;
	w[0] = '.';
	memcpy(w + 1, word, (size_t)n);
	w[n + 1] = '.';
	memset(pts, 0, sizeof pts);
	for (int i = 0; i < wl; i++) {
		for (int j = 1; j <= wl - i; j++) {
			HNode *h = get(pat, HBUCKETS, w + i, j);
			if (!h) continue;
			for (int k = 0; k <= j; k++)
				if (h->val[k] > pts[i + k]) pts[i + k] = h->val[k];
		}
	}
	// pts index i+1 corresponds to "before char i" of the original word
	for (int i = LEFTMIN; i <= n - RIGHTMIN; i++) out[i] = pts[i + 1] & 1;
}
