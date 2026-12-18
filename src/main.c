// Folio — layout, pagination and UI.
#include "folio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>

// ================================================================== diagnostics
const char *g_stage = "start";
char g_stage_arg[512];

void stage(const char *what, const char *arg)
{
	g_stage = what;
	snprintf(g_stage_arg, sizeof g_stage_arg, "%s", arg ? arg : "");
	fprintf(stderr, "folio: %s%s%s\n", what, arg ? " " : "", arg ? arg : "");
}

// ================================================================== settings
static const int   SIZES[] = { 18, 20, 22, 24, 26, 28, 31, 34, 38 };
static const float SPACINGS[] = { 1.2f, 1.3f, 1.4f, 1.5f, 1.65f };
static const int   MARGINS[] = { 26, 40, 56 };
static const char *MARGIN_NAMES[] = { "Narrow", "Medium", "Wide" };
#define NSIZES 9
#define NSPACINGS 5
#define NMARGINS 3

static struct {
	int size, spacing, margin, justify, hyphen, fam, refresh;
} S = { 3, 2, 1, 1, 1, 0, 6 };

static char data_dir[1024], state_dir[1024];

static void settings_load(void)
{
	char path[1100];
	snprintf(path, sizeof path, "%s/settings.txt", state_dir);
	FILE *f = fopen(path, "r");
	if (!f) return;
	char k[64];
	int v;
	while (fscanf(f, "%63s %d", k, &v) == 2) {
		if (!strcmp(k, "size")) S.size = v;
		else if (!strcmp(k, "spacing")) S.spacing = v;
		else if (!strcmp(k, "margin")) S.margin = v;
		else if (!strcmp(k, "justify")) S.justify = v;
		else if (!strcmp(k, "hyphen")) S.hyphen = v;
		else if (!strcmp(k, "font")) S.fam = v;
		else if (!strcmp(k, "refresh")) S.refresh = v;
	}
	fclose(f);
	if (S.size < 0 || S.size >= NSIZES) S.size = 3;
	if (S.spacing < 0 || S.spacing >= NSPACINGS) S.spacing = 2;
	if (S.margin < 0 || S.margin >= NMARGINS) S.margin = 1;
	if (S.fam < 0 || S.fam >= fonts_count()) S.fam = 0;
	if (S.refresh < 0 || S.refresh > 20) S.refresh = 6;
}

static void settings_save(void)
{
	char path[1100];
	snprintf(path, sizeof path, "%s/settings.txt", state_dir);
	FILE *f = fopen(path, "w");
	if (!f) return;
	fprintf(f, "size %d\nspacing %d\nmargin %d\njustify %d\nhyphen %d\nfont %d\nrefresh %d\n", S.size, S.spacing,
		S.margin, S.justify, S.hyphen, S.fam, S.refresh);
	fclose(f);
}

// UI typography (always the first family, usually Literata)
#define UI 0
#define INK 0
#define GRAY 105
#define LIGHT 170
#define SEL_BG 226

// ================================================================== reading position storage
static unsigned long fnv(const char *s)
{
	unsigned long h = 1469598103u;
	while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
	return h & 0xffffffffu;
}

static void pos_path(const char *book, char *out, size_t n)
{
	snprintf(out, n, "%s/%08lx.pos", state_dir, fnv(book));
}

static int pos_load(const char *book, int *chap, int *off, float *pct, time_t *when)
{
	char p[1100];
	pos_path(book, p, sizeof p);
	FILE *f = fopen(p, "r");
	if (!f) return 0;
	int c = 0, o = 0;
	float pc = 0;
	int ok = fscanf(f, "%d %d %f", &c, &o, &pc) >= 2;
	fclose(f);
	if (!ok) return 0;
	if (chap) *chap = c;
	if (off) *off = o;
	if (pct) *pct = pc;
	if (when) {
		struct stat st;
		*when = stat(p, &st) ? 0 : st.st_mtime;
	}
	return 1;
}

static void pos_save(const char *book, int chap, int off, float pct)
{
	char p[1100];
	pos_path(book, p, sizeof p);
	FILE *f = fopen(p, "w");
	if (!f) return;
	fprintf(f, "%d %d %.4f\n", chap, off, pct);
	fclose(f);
}

// ================================================================== layout
typedef struct {
	int   c0, c1;     // char range [c0, c1)
	int   blk;
	short x;          // offset from left margin
	short w;          // natural width
	float extra;      // extra width per space (justification)
	short h;          // line box height
	short before;     // space above
	uint8_t hy;       // draw a hyphen at the end
	uint8_t kind;     // block type
	uint8_t first;    // first line of its block
	uint8_t last;     // last line of its block
	short ih;         // image height (B_IMG lines)
	short img;        // image index (B_IMG lines)
} Line;

typedef struct {
	int l0, l1;  // lines [l0, l1)
} Page;

static Book    book;
static int     book_open_ok;
static Chapter chap;
static int     chap_idx = -1;
static Line   *lines;
static int     nlines, lcap;
static Page   *pages;
static int     npages, pcap;
static int     page;           // current page in chapter

static int text_top(void) { return 64; }
static int text_bottom(void) { return SCR_H - 54; }
static int margin(void) { return MARGINS[S.margin]; }

static float kind_px(int kind)
{
	float px = (float)SIZES[S.size];
	switch (kind) {
	case B_H1: return roundf(px * 1.75f);
	case B_H2: return roundf(px * 1.45f);
	case B_H3: return roundf(px * 1.12f);
	case B_PRE: return roundf(px * 0.85f);
	default: return px;
	}
}

static int kind_style(int kind) { return kind == B_H3 ? ST_IT : 0; }

static int line_h(int kind)
{
	float px = kind_px(kind);
	float sp = SPACINGS[S.spacing];
	if (kind == B_H1 || kind == B_H2) sp = 1.2f;
	if (kind == B_PRE) sp = 1.2f;
	return (int)lrintf(px * sp);
}

static inline int ch_style(const Ch *c, int kind) { return (c->st | kind_style(kind)) & 3; }

// advance of char i (with kerning against the previous char of the same run)
static float ch_adv(const Ch *ch, int i, int start, int kind, float px)
{
	uint32_t c = ch[i].cp;
	if (c == 0xAD || c == '\n' || c == 0x200C || c == 0x200D) return 0;
	int st = ch_style(&ch[i], kind);
	if (c == 0xA0) c = ' ';
	float a = font_adv(S.fam, st, px, c);
	if (i > start && c != ' ') {
		uint32_t p = ch[i - 1].cp;
		if (p != ' ' && p != 0xAD && p != '\n' && ch_style(&ch[i - 1], kind) == st) a += font_kern(S.fam, st, px, p, c);
	}
	return a;
}

static void add_line(Line l)
{
	if (nlines == lcap) {
		lcap = lcap ? lcap * 2 : 512;
		lines = realloc(lines, sizeof(Line) * (size_t)lcap);
	}
	lines[nlines++] = l;
}

static int is_letter(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Hyphenation candidates inside word [s,e): fills brk[k-s]=1 if a break before k is allowed.
static void word_breaks(const Ch *ch, int s, int e, uint8_t *brk)
{
	memset(brk, 0, (size_t)(e - s + 1));
	int shy = 0;
	for (int i = s; i < e; i++)
		if (ch[i].cp == 0xAD) { brk[i + 1 - s] = 1; shy = 1; }
		else if ((ch[i].cp == '-' || ch[i].cp == 0x2014 || ch[i].cp == 0x2013) && i + 1 < e && i > s)
			brk[i + 1 - s] = 2;  // break after an existing dash (no extra hyphen)
	if (shy || !S.hyphen || !hyph_ready()) return;
	// hyphenate each letter run of length >= 5
	int i = s;
	while (i < e) {
		while (i < e && !is_letter(ch[i].cp)) i++;
		int a = i;
		while (i < e && is_letter(ch[i].cp)) i++;
		int n = i - a;
		if (n < 5 || n > 60) continue;
		// skip if this run is glued to non-ASCII letters (é etc.)
		if ((a > s && ch[a - 1].cp > 0x7F && ch[a - 1].cp != 0x2019) || (i < e && ch[i].cp > 0x7F && ch[i].cp != 0x2019 &&
		     ch[i].cp != 0x201D && ch[i].cp != 0x2014 && ch[i].cp != 0x2026))
			continue;
		char w[64];
		uint8_t pts[64];
		for (int k = 0; k < n; k++) w[k] = (char)(ch[a + k].cp | 0x20);
		// don't hyphenate words that start with a capital (names) unless long
		if (ch[a].cp < 'a' && n < 9) continue;
		hyph_word(w, n, pts);
		for (int k = 1; k < n; k++)
			if (pts[k]) brk[a + k - s] = 1;
	}
}

static float *advbuf;
static int advcap;

static void layout_block(int bi, int first_in_chapter)
{
	Block *b = &chap.blk[bi];
	int kind = b->type;
	float px = kind_px(kind);
	int lh = line_h(kind);
	int avail = SCR_W - 2 * margin();
	int inset = 0;
	if (b->flags & BF_QUOTE) inset = (int)(px * 1.5f);
	if (b->flags & BF_LIST) inset += (int)(px * 1.2f);
	avail -= 2 * inset;
	if (b->flags & BF_LIST) avail += (int)(px * 1.2f);  // list items only inset on the left

	int before = 0;
	int plh = line_h(B_P);
	switch (kind) {
	case B_H1:
	case B_H2: before = first_in_chapter ? (text_bottom() - text_top()) / 7 : plh * 2; break;
	case B_H3: before = first_in_chapter ? (text_bottom() - text_top()) / 9 : (bi && chap.blk[bi - 1].type <= B_H2 && chap.blk[bi - 1].type) ? plh / 2 : plh; break;
	case B_HR: break;
	default:
		if (bi && chap.blk[bi - 1].type >= B_H1 && chap.blk[bi - 1].type <= B_H3) before = plh;
		else if (b->flags & BF_QUOTE && !(bi && chap.blk[bi - 1].flags & BF_QUOTE)) before = plh / 2;
		else if (!(b->flags & BF_QUOTE) && bi && chap.blk[bi - 1].flags & BF_QUOTE) before = plh / 2;
		else if (bi && chap.blk[bi - 1].type == B_HR) before = 0;
		else if (b->flags & BF_CENTER || kind == B_PRE) before = plh / 3;
		break;
	}

	if (kind == B_HR) {
		Line l = { b->start, b->start, bi, 0, 0, 0, (short)(plh * 2), 0, 0, B_HR, 1, 1, 0, 0 };
		add_line(l);
		return;
	}
	if (kind == B_IMG) {
		int ii = b->len;
		if (chap.imgw[ii] == 0) {
			int w = 0, h = 0;
			stage("probe image", chap.img[ii]);
			if (img_probe(&book, chap.img[ii], &w, &h) && w < 32000 && h < 32000) {
				chap.imgw[ii] = (short)w;
				chap.imgh[ii] = (short)h;
			} else chap.imgw[ii] = chap.imgh[ii] = -1;
		}
		if (chap.imgw[ii] <= 0) return;  // unreadable: leave it out
		int W = SCR_W - 2 * margin();
		int H = text_bottom() - text_top() - plh;
		// ornaments and small pictures stay at their own size; illustrations
		// at least 60% of the column wide are fitted to the column (up to 2x)
		float sc = chap.imgw[ii] * 5 >= W * 3 ? 2.0f : 1.0f;
		if (W / (float)chap.imgw[ii] < sc) sc = W / (float)chap.imgw[ii];
		if (H / (float)chap.imgh[ii] < sc) sc = H / (float)chap.imgh[ii];
		int dw = (int)(chap.imgw[ii] * sc), dh = (int)(chap.imgh[ii] * sc);
		if (dw < 1) dw = 1;
		if (dh < 1) dh = 1;
		Line l;
		memset(&l, 0, sizeof l);
		l.c0 = l.c1 = b->start;
		l.img = (short)ii;
		l.blk = bi;
		l.kind = B_IMG;
		l.x = (short)((W - dw) / 2);
		l.w = (short)dw;
		l.ih = (short)dh;
		l.h = (short)(dh + plh / 2);
		l.before = (short)(bi ? plh / 2 : 0);
		l.first = l.last = 1;
		add_line(l);
		return;
	}

	int s = b->start, e = b->start + b->len;
	if (b->len > advcap) {
		advcap = b->len * 2;
		advbuf = realloc(advbuf, sizeof(float) * (size_t)advcap);
	}
	float *adv = advbuf - s;  // index by absolute char position
	for (int i = s; i < e; i++) adv[i] = ch_adv(chap.ch, i, s, kind, px);

	int center = (b->flags & BF_CENTER) || kind == B_H1 || kind == B_H2 || kind == B_H3;
	int right = (b->flags & BF_RIGHT) != 0;
	int verse = 0;
	for (int k = b->start; k < b->start + b->len && !verse; k++)
		if (chap.ch[k].cp == '\n') verse = 1;
	if (verse && kind == B_P && bi && !before) before = plh / 2;
	int indent = (kind == B_P && !verse && !(b->flags & (BF_NOINDENT | BF_CENTER | BF_RIGHT))) ? (int)lrintf(px * 1.4f) : 0;
	float hyw = font_adv(S.fam, 0, px, '-');
	float spw = font_adv(S.fam, 0, px, ' ');
	int prev_hy = 0;
	int first = 1;
	uint8_t brk[256];

	int i = s;
	while (i < e) {
		while (i < e && chap.ch[i].cp == ' ') i++;
		if (i >= e) break;
		int lstart = i;
		float lw = 0;
		int myavail = avail - (first ? indent : 0);
		int lend = -1;         // end of the line (exclusive)
		int next = -1;         // where the next line starts
		int hy = 0;
		int forced = 0;
		float wend = 0;        // width at lend
		while (i < e) {
			// next word [ws, we)
			int ws = i, we = i;
			while (we < e && chap.ch[we].cp != ' ' && chap.ch[we].cp != '\n') we++;
			float ww = 0;
			for (int k = ws; k < we; k++) ww += adv[k];
			if (lw + ww <= myavail || lend < 0) {
				if (lw + ww <= myavail) {
					lw += ww;
					lend = we;
					wend = lw;
					i = we;
					if (i < e && chap.ch[i].cp == '\n') { forced = 1; next = i + 1; break; }
					if (i < e && chap.ch[i].cp == ' ') {
						lw += adv[i];
						i++;
					}
					continue;
				}
			}
			// word doesn't fit: try to hyphenate it
			int wl = we - ws;
			int best = -1;
			float bestw = 0;
			int dash = 0;
			float slack = myavail - wend;
			int try_hy = wl < 250 && (!prev_hy || slack > myavail * 0.2f) && (S.justify || slack > myavail * 0.15f);
			if (kind >= B_H1 && kind <= B_H3) try_hy = 0;
			if (lend < 0) try_hy = 1;
			if (try_hy) {
				word_breaks(chap.ch, ws, we, brk);
				float pw = 0;
				for (int k = ws; k < we; k++) {
					if (k > ws && brk[k - ws]) {
						float need = pw + (brk[k - ws] == 2 ? 0 : hyw);
						if (lw + need <= myavail) { best = k; bestw = lw + need; dash = brk[k - ws] == 2; }
						else break;
					}
					pw += adv[k];
				}
			}
			if (best > 0) {
				lend = best;
				wend = bestw;
				hy = !dash;
				next = best;
			} else if (lend < 0) {
				// a single word wider than the line: break it anywhere
				float pw = 0;
				int k = ws;
				while (k < we && pw + adv[k] <= myavail) pw += adv[k++];
				if (k == ws) k = ws + 1;
				lend = k;
				wend = pw;
				next = k;
			} else {
				next = ws;
			}
			break;
		}
		if (next < 0) next = i;
		// trim trailing spaces from the measured width
		int c1 = lend;
		while (c1 > lstart && chap.ch[c1 - 1].cp == ' ') { c1--; }
		int nsp = 0;
		for (int k = lstart; k < c1; k++)
			if (chap.ch[k].cp == ' ') nsp++;
		int last = next >= e;
		Line l;
		memset(&l, 0, sizeof l);
		l.c0 = lstart;
		l.c1 = c1;
		l.blk = bi;
		l.kind = (uint8_t)kind;
		l.hy = (uint8_t)hy;
		l.h = (short)lh;
		l.before = (short)(first ? before : 0);
		l.first = (uint8_t)first;
		l.last = (uint8_t)last;
		l.w = (short)lrintf(wend);
		int x = inset + (first ? indent : 0);
		if (center) x += (myavail - l.w) / 2;
		else if (right) x += myavail - l.w;
		else if (S.justify && !last && !forced && nsp > 0 && kind != B_PRE) {
			float ex = (myavail - wend) / nsp;
			if (ex < spw * 8.0f || nsp > 2) l.extra = ex;
		}
		l.x = (short)x;
		add_line(l);
		prev_hy = hy;
		first = 0;
		i = next;
	}
}

static void add_page(int l0, int l1)
{
	if (npages == pcap) {
		pcap = pcap ? pcap * 2 : 64;
		pages = realloc(pages, sizeof(Page) * (size_t)pcap);
	}
	pages[npages].l0 = l0;
	pages[npages].l1 = l1;
	npages++;
}

static void paginate(void)
{
	npages = 0;
	int H = text_bottom() - text_top();
	int y = 0, p0 = 0;
	for (int i = 0; i < nlines; i++) {
		Line *l = &lines[i];
		int before = (y == 0 && i != 0) ? 0 : l->before;
		int need = before + l->h;
		int brk = y > 0 && y + need > H;
		if (!brk && y > 0 && i + 1 < nlines) {
			Line *n = &lines[i + 1];
			// keep headings with the following text
			if (l->kind >= B_H1 && l->kind <= B_H3 && l->last && n->kind == B_P && y + need + n->before + n->h * 2 > H)
				brk = 1;
			// no orphans: first line of a multi-line paragraph alone at the bottom
			if (l->kind == B_P && l->first && !l->last && y + need + n->h > H) brk = 1;
		}
		if (brk) {
			add_page(p0, i);
			p0 = i;
			y = 0;
			need = l->h;
		}
		y += need;
	}
	if (p0 < nlines || npages == 0) add_page(p0, nlines);
}

static void layout_chapter(void)
{
	nlines = 0;
	for (int b = 0; b < chap.nblk; b++) layout_block(b, b == 0);
	paginate();
}

static int page_of_offset(int off)
{
	for (int p = 0; p < npages; p++) {
		int l1 = pages[p].l1;
		if (l1 >= nlines || lines[l1].c0 > off) return p;
	}
	return npages ? npages - 1 : 0;
}

static int page_offset(int p)
{
	if (p < 0 || p >= npages || pages[p].l0 >= nlines) return 0;
	return lines[pages[p].l0].c0;
}

static int load_chapter(int idx)
{
	if (idx < 0 || idx >= book.nspine) return 0;
	char ib[32];
	snprintf(ib, sizeof ib, "%d", idx);
	stage("load chapter", ib);
	chapter_free(&chap);
	int ok = book_load_chapter(&book, idx, &chap);
	if (!ok) chapter_free(&chap);  // lay out an empty chapter so nothing points at freed text
	stage("layout chapter", ib);
	chap_idx = idx;
	layout_chapter();
	return ok;
}

static float book_pct(void)
{
	if (!book.total_size) return 0;
	size_t before = 0;
	for (int i = 0; i < chap_idx; i++) before += book.spine_size[i];
	float within = npages > 1 ? (float)page / (float)(npages - 1) : 1.f;
	if (npages <= 1) within = 1.f;
	return ((float)before + within * (float)book.spine_size[chap_idx]) / (float)book.total_size;
}

static void save_position(void)
{
	if (book_open_ok) pos_save(book.path, chap_idx, page_offset(page), book_pct());
}

// ================================================================== drawing the page
static void draw_line(const Line *l, int top)
{
	int baseline;
	float px = kind_px(l->kind);
	if (l->kind == B_HR) {
		// a small centred ornament
		int cy = top + l->h / 2;
		int cx = SCR_W / 2;
		if (font_has(S.fam, 0, 0x2042)) {
			float w = font_adv(S.fam, 0, px, 0x2042);
			font_draw(S.fam, 0, px, 0x2042, (int)(cx - w / 2), cy + (int)(px * 0.35f), 60);
		} else {
			for (int k = -1; k <= 1; k++) gfx_fill(cx + k * 18 - 2, cy - 2, 4, 4, 60);
		}
		return;
	}
	if (l->kind == B_IMG) {
		if (!img_draw(&book, chap.img[l->img], margin() + l->x, top, l->w, l->ih)) {
			gfx_fill(margin() + l->x, top, l->w, l->ih, 235);
		}
		return;
	}
	float asc = font_ascent(S.fam, px), desc = font_descent(S.fam, px);
	baseline = top + (int)lrintf((l->h - (asc - desc)) / 2 + asc);
	float x = (float)(margin() + l->x);
	int s = chap.blk[l->blk].start;
	uint8_t ink = (l->kind >= B_H1 && l->kind <= B_H3) ? 20 : INK;
	for (int i = l->c0; i < l->c1; i++) {
		uint32_t c = chap.ch[i].cp;
		float a = ch_adv(chap.ch, i, (i == l->c0) ? i : s, l->kind, px);
		if (c == ' ') {
			x += a + l->extra;
			continue;
		}
		if (c == 0xAD || c == '\n') continue;
		if (c == 0xA0) c = ' ';
		// kerning was folded into a; draw at the kerned position
		float k = a - font_adv(S.fam, ch_style(&chap.ch[i], l->kind), px, c);
		font_draw(S.fam, ch_style(&chap.ch[i], l->kind), px, c, (int)lrintf(x + k), baseline, ink);
		x += a;
	}
	if (l->hy) font_draw(S.fam, ch_style(&chap.ch[l->c1 > l->c0 ? l->c1 - 1 : l->c0], l->kind), px, '-', (int)lrintf(x), baseline, ink);
}

static void fmt_pct(char *buf, size_t n, float pct)
{
	int v = (int)floorf(pct * 100.f + 0.0001f);
	if (v > 100) v = 100;
	snprintf(buf, n, "%d%%", v);
}

static int is_cover_chapter(void)
{
	return chap.nblk == 1 && chap.blk[0].type == B_IMG && chap.imgw[chap.blk[0].len] > 0;
}

static int page_has_image(void)
{
	if (npages == 0) return 0;
	for (int i = pages[page].l0; i < pages[page].l1; i++)
		if (lines[i].kind == B_IMG) return 1;
	return 0;
}

static void draw_page(void)
{
	stage("draw page", NULL);
	gfx_clear(255);
	if (npages == 0) return;
	if (is_cover_chapter()) {
		// a page that is only an image: show it as large as the screen allows
		int ii = chap.blk[0].len;
		int w = chap.imgw[ii], h = chap.imgh[ii];
		float sc = SCR_W / (float)w;
		if (SCR_H / (float)h < sc) sc = SCR_H / (float)h;
		int dw = (int)(w * sc), dh = (int)(h * sc);
		if (!img_draw(&book, chap.img[ii], (SCR_W - dw) / 2, (SCR_H - dh) / 2, dw, dh))
			gfx_text(UI, ST_IT, 18, SCR_W / 2 - 40, SCR_H / 2, GRAY, "Illustration", 0);
		return;
	}
	Page *p = &pages[page];
	int y = text_top();
	for (int i = p->l0; i < p->l1; i++) {
		Line *l = &lines[i];
		int before = (i == p->l0 && i != 0) ? 0 : l->before;
		y += before;
		draw_line(l, y);
		y += l->h;
	}
	// running head (not on a chapter's opening page)
	char buf[300];
	if (page > 0) {
		const char *t = book_chapter_title(&book, chap_idx);
		float px = 15;
		float maxw = SCR_W - 2 * margin();
		float w = gfx_text_w(UI, ST_IT, px, t, 0);
		if (w > maxw) w = maxw;
		gfx_text_fit(UI, ST_IT, px, (SCR_W - w) / 2, 38, GRAY, t, maxw);
	}
	// folio line
	int fy = SCR_H - 24;
	snprintf(buf, sizeof buf, "%d / %d", page + 1, npages);
	gfx_text(UI, 0, 15, (float)margin(), fy, GRAY, buf, 0.5f);
	char pc[16];
	fmt_pct(pc, sizeof pc, book_pct());
	float w = gfx_text_w(UI, 0, 15, pc, 0.5f);
	gfx_text(UI, 0, 15, SCR_W - margin() - w, fy, GRAY, pc, 0.5f);
	// hairline progress
	int bx = margin() + 70, bw = SCR_W - 2 * margin() - 140;
	gfx_fill(bx, fy - 5, bw, 1, 205);
	gfx_fill(bx, fy - 6, (int)lrintf(bw * book_pct()), 3, 90);
}

// ================================================================== library
typedef struct {
	char path[1024];
	char title[256];
	char author[256];
	float pct;
	time_t when;
	int started;
	long size;
	time_t mtime;
} Entry;

static Entry *lib;
static int nlib;

static int ends_with(const char *s, const char *suf)
{
	size_t a = strlen(s), b = strlen(suf);
	return a >= b && !strcasecmp(s + a - b, suf);
}

static void lib_add(const char *path, struct stat *st)
{
	lib = realloc(lib, sizeof(Entry) * (size_t)(nlib + 1));
	Entry *e = &lib[nlib++];
	memset(e, 0, sizeof *e);
	snprintf(e->path, sizeof e->path, "%s", path);
	e->size = (long)st->st_size;
	e->mtime = st->st_mtime;
}

static void scan_dir(const char *dir, int depth)
{
	DIR *d = opendir(dir);
	if (!d) return;
	struct dirent *de;
	while ((de = readdir(d))) {
		if (de->d_name[0] == '.') continue;
		char p[1024];
		snprintf(p, sizeof p, "%s/%s", dir, de->d_name);
		struct stat st;
		if (stat(p, &st)) continue;
		if (S_ISDIR(st.st_mode)) {
			if (depth < 3 && !ends_with(de->d_name, ".sdr")) scan_dir(p, depth + 1);
		} else if (ends_with(de->d_name, ".epub") || ends_with(de->d_name, ".txt")) {
			lib_add(p, &st);
		}
	}
	closedir(d);
}

static int title_cmp(const char *a, const char *b)
{
	// ignore leading articles
	static const char *art[] = { "The ", "A ", "An ", NULL };
	for (int i = 0; art[i]; i++) {
		size_t n = strlen(art[i]);
		if (!strncasecmp(a, art[i], n)) a += n;
		if (!strncasecmp(b, art[i], n)) b += n;
	}
	return strcasecmp(a, b);
}

static int lib_cmp(const void *x, const void *y)
{
	const Entry *a = x, *b = y;
	if (a->started != b->started) return b->started - a->started;
	if (a->started && a->when != b->when) return a->when > b->when ? -1 : 1;
	return title_cmp(a->title, b->title);
}

static void lib_scan(void)
{
	free(lib);
	lib = NULL;
	nlib = 0;
	stage("scan documents", plat_docs_dir());
	scan_dir(plat_docs_dir(), 0);
	char nb[32];
	snprintf(nb, sizeof nb, "%d", nlib);
	stage("books found", nb);
	// metadata cache
	char cpath[1100];
	snprintf(cpath, sizeof cpath, "%s/library.cache", state_dir);
	FILE *f = fopen(cpath, "r");
	if (f) {
		char line[2048];
		while (fgets(line, sizeof line, f)) {
			char *fld[5];
			int nf = 0;
			char *s = line;
			line[strcspn(line, "\n")] = 0;
			while (nf < 5) {
				fld[nf++] = s;
				char *t = strchr(s, '\t');
				if (!t) break;
				*t = 0;
				s = t + 1;
			}
			if (nf < 5) continue;
			for (int i = 0; i < nlib; i++)
				if (!strcmp(lib[i].path, fld[0]) && lib[i].size == atol(fld[1]) && (long)lib[i].mtime == atol(fld[2])) {
					snprintf(lib[i].title, sizeof lib[i].title, "%s", fld[3]);
					snprintf(lib[i].author, sizeof lib[i].author, "%s", fld[4]);
				}
		}
		fclose(f);
	}
	for (int i = 0; i < nlib; i++) {
		if (!lib[i].title[0]) stage("read metadata", lib[i].path);
		if (!lib[i].title[0]) book_meta(lib[i].path, lib[i].title, sizeof lib[i].title, lib[i].author, sizeof lib[i].author);
		for (char *c = lib[i].title; *c; c++) if (*c == '\t') *c = ' ';
		for (char *c = lib[i].author; *c; c++) if (*c == '\t') *c = ' ';
		lib[i].started = pos_load(lib[i].path, NULL, NULL, &lib[i].pct, &lib[i].when);
	}
	f = fopen(cpath, "w");
	if (f) {
		for (int i = 0; i < nlib; i++)
			fprintf(f, "%s\t%ld\t%ld\t%s\t%s\n", lib[i].path, lib[i].size, (long)lib[i].mtime, lib[i].title, lib[i].author);
		fclose(f);
	}
	if (nlib > 1) qsort(lib, (size_t)nlib, sizeof(Entry), lib_cmp);
}

static int lib_sel, lib_page;
#define LIB_M 40
#define ROW_H 76
#define HERO_H 196

static int list_top(int pg, int hero) { return (pg == 0 && hero) ? 92 + HERO_H + 40 : 116; }
static int rows_on(int pg, int hero) { return (SCR_H - 70 - list_top(pg, hero)) / ROW_H; }

// Map entry index -> page
static int entry_page(int idx, int hero)
{
	if (hero && idx == 0) return 0;
	int k = idx - (hero ? 1 : 0);
	int r0 = rows_on(0, hero);
	if (k < r0) return 0;
	return 1 + (k - r0) / rows_on(1, hero);
}

static int lib_pages(int hero)
{
	int n = nlib - (hero ? 1 : 0);
	if (n <= rows_on(0, hero)) return 1;
	return 1 + (n - rows_on(0, hero) + rows_on(1, hero) - 1) / rows_on(1, hero);
}

static void tracked_label(float x, int y, const char *s, uint8_t g)
{
	char up[256];
	size_t i = 0;
	for (; s[i] && i < sizeof up - 1; i++) up[i] = (s[i] >= 'a' && s[i] <= 'z') ? (char)(s[i] - 32) : s[i];
	up[i] = 0;
	gfx_text(UI, 0, 13, x, y, g, up, 2.2f);
}

static void draw_status(void)
{
	tracked_label(LIB_M, 46, "Folio", INK);
	char buf[64] = "";
	time_t now = time(NULL);
	struct tm tm;
	localtime_r(&now, &tm);
	int bat = plat_battery();
	if (bat >= 0) snprintf(buf, sizeof buf, "%02d:%02d   %d%%", tm.tm_hour, tm.tm_min, bat);
	else snprintf(buf, sizeof buf, "%02d:%02d", tm.tm_hour, tm.tm_min);
	float w = gfx_text_w(UI, 0, 14, buf, 0.5f);
	gfx_text(UI, 0, 14, SCR_W - LIB_M - w, 46, GRAY, buf, 0.5f);
	gfx_fill(LIB_M, 60, SCR_W - 2 * LIB_M, 1, INK);
}

// Word-wrap a title into up to maxl lines; returns number of lines drawn.
static int draw_wrapped(int fam, int st, float px, float x, int y, int lh, float maxw, int maxl, uint8_t g, const char *s)
{
	char line[512];
	int nl = 0;
	const char *p = s;
	while (*p && nl < maxl) {
		while (*p == ' ') p++;
		const char *best = NULL;
		const char *q = p;
		for (;;) {
			const char *we = q;
			while (*we && *we != ' ') we++;
			size_t n = (size_t)(we - p);
			if (n >= sizeof line) break;
			memcpy(line, p, n);
			line[n] = 0;
			if (gfx_text_w(fam, st, px, line, 0) > maxw && best) break;
			best = we;
			if (!*we) break;
			q = we + 1;
		}
		if (!best) break;
		size_t n = (size_t)(best - p);
		memcpy(line, p, n);
		line[n] = 0;
		if (nl == maxl - 1 && *best) gfx_text_fit(fam, st, px, x, y + nl * lh, g, p, maxw);
		else gfx_text_fit(fam, st, px, x, y + nl * lh, g, line, maxw);
		nl++;
		p = best;
	}
	return nl;
}

static void draw_bar_marker(int y, int h)
{
	gfx_fill(0, y, SCR_W, h, SEL_BG);
	gfx_fill(LIB_M - 22, y + 10, 5, h - 20, INK);
}

static void draw_library(void)
{
	stage("draw library", NULL);
	gfx_clear(255);
	draw_status();
	if (nlib == 0) {
		gfx_text(UI, 0, 30, LIB_M, 190, INK, "No books yet", 0);
		draw_wrapped(UI, ST_IT, 19, LIB_M, 240, 30, SCR_W - 2 * LIB_M, 6, GRAY,
			     "Connect your Kindle over USB and copy .epub or .txt files into the documents folder. "
			     "Then press Menu here to look again.");
		return;
	}
	int hero = lib[0].started;
	int pg = lib_page;
	char buf[64];
	if (pg == 0 && hero) {
		Entry *e = &lib[0];
		int y = 92;
		if (lib_sel == 0) draw_bar_marker(y - 8, HERO_H);
		tracked_label(LIB_M, y + 22, "Continue reading", GRAY);
		int n = draw_wrapped(UI, 0, 34, LIB_M, y + 72, 40, SCR_W - 2 * LIB_M, 2, INK, e->title);
		int ay = y + 72 + (n - 1) * 40 + 34;
		if (e->author[0]) gfx_text_fit(UI, ST_IT, 19, LIB_M, ay, GRAY, e->author, SCR_W - 2 * LIB_M);
		int by = y + HERO_H - 34;
		int bw = SCR_W - 2 * LIB_M - 70;
		gfx_fill(LIB_M, by, bw, 2, LIGHT);
		gfx_fill(LIB_M, by - 1, (int)lrintf(bw * e->pct), 4, INK);
		fmt_pct(buf, sizeof buf, e->pct);
		float w = gfx_text_w(UI, 0, 15, buf, 0.5f);
		gfx_text(UI, 0, 15, SCR_W - LIB_M - w, by + 6, GRAY, buf, 0.5f);
	}
	int top = list_top(pg, hero);
	snprintf(buf, sizeof buf, "Library  \xC2\xB7  %d", nlib);
	tracked_label(LIB_M, top - 18, buf, GRAY);
	gfx_fill(LIB_M, top - 6, SCR_W - 2 * LIB_M, 1, 200);
	int rows = rows_on(pg, hero);
	// first entry index on this page
	int first = hero ? 1 : 0;
	if (pg > 0) first += rows_on(0, hero) + (pg - 1) * rows_on(1, hero);
	for (int r = 0; r < rows && first + r < nlib; r++) {
		int idx = first + r;
		Entry *e = &lib[idx];
		int y = top + r * ROW_H;
		if (idx == lib_sel) draw_bar_marker(y, ROW_H);
		float maxw = SCR_W - 2 * LIB_M - (e->started ? 60 : 0);
		gfx_text_fit(UI, 0, 22, LIB_M, y + 34, INK, e->title, maxw);
		if (e->author[0]) gfx_text_fit(UI, ST_IT, 16, LIB_M, y + 58, GRAY, e->author, maxw);
		if (e->started) {
			fmt_pct(buf, sizeof buf, e->pct);
			float w = gfx_text_w(UI, 0, 15, buf, 0.5f);
			gfx_text(UI, 0, 15, SCR_W - LIB_M - w, y + 34, GRAY, buf, 0.5f);
		}
		if (idx != lib_sel && r + 1 < rows && idx + 1 < nlib && idx + 1 != lib_sel) gfx_fill(LIB_M, y + ROW_H - 1, SCR_W - 2 * LIB_M, 1, 228);
	}
	int np = lib_pages(hero);
	if (np > 1) {
		snprintf(buf, sizeof buf, "%d / %d", pg + 1, np);
		float w = gfx_text_w(UI, 0, 15, buf, 0.5f);
		gfx_text(UI, 0, 15, (SCR_W - w) / 2, SCR_H - 26, GRAY, buf, 0.5f);
	}
}

// ================================================================== reader menu
enum { MI_TOC, MI_SIZE, MI_SPACING, MI_MARGIN, MI_ALIGN, MI_HYPH, MI_FONT, MI_REFRESH, MI_LIBRARY, MI_EXIT, MI_COUNT };
static const char *MI_LABEL[MI_COUNT] = { "Contents", "Text size", "Line spacing", "Margins", "Alignment", "Hyphenation",
					  "Typeface", "Full refresh", "Library", "Exit to Kindle" };
static int menu_sel;
#define MENU_ROW 48
#define MENU_H (MI_COUNT * MENU_ROW + 64)

static void menu_value(int i, char *buf, size_t n)
{
	buf[0] = 0;
	switch (i) {
	case MI_SIZE: snprintf(buf, n, "%d", SIZES[S.size]); break;
	case MI_SPACING: snprintf(buf, n, "%.2g", (double)SPACINGS[S.spacing]); break;
	case MI_MARGIN: snprintf(buf, n, "%s", MARGIN_NAMES[S.margin]); break;
	case MI_ALIGN: snprintf(buf, n, "%s", S.justify ? "Justified" : "Ragged right"); break;
	case MI_HYPH: snprintf(buf, n, "%s", S.hyphen ? "On" : "Off"); break;
	case MI_FONT: snprintf(buf, n, "%s", font_name(S.fam)); break;
	case MI_REFRESH:
		if (S.refresh == 0) snprintf(buf, n, "Every page");
		else snprintf(buf, n, "Every %d pages", S.refresh);
		break;
	case MI_TOC: snprintf(buf, n, "%d chapters", book.ntoc ? book.ntoc : book.nspine); break;
	}
}

static void draw_menu(void)
{
	int y0 = SCR_H - MENU_H;
	gfx_fill(0, y0, SCR_W, MENU_H, 255);
	gfx_fill(0, y0, SCR_W, 2, INK);
	tracked_label(LIB_M, y0 + 38, "Reading", GRAY);
	char buf[64];
	for (int i = 0; i < MI_COUNT; i++) {
		int y = y0 + 56 + i * MENU_ROW;
		if (i == menu_sel) draw_bar_marker(y, MENU_ROW);
		int st = (i >= MI_LIBRARY) ? ST_IT : 0;
		gfx_text(UI, st, 20, LIB_M, y + 32, INK, MI_LABEL[i], 0);
		menu_value(i, buf, sizeof buf);
		int adjustable = i >= MI_SIZE && i <= MI_REFRESH;
		float w = gfx_text_w(UI, 0, 18, buf, 0);
		float x = SCR_W - LIB_M - w - (adjustable && i == menu_sel ? 22 : 0);
		gfx_text(UI, 0, 18, x, y + 32, i == menu_sel ? INK : GRAY, buf, 0);
		if (adjustable && i == menu_sel) {
			gfx_text(UI, 0, 18, x - 22, y + 32, INK, "\xE2\x80\xB9", 0);           // ‹
			gfx_text(UI, 0, 18, SCR_W - LIB_M - 10, y + 32, INK, "\xE2\x80\xBA", 0); // ›
		}
		if (i == MI_TOC && i != menu_sel) gfx_fill(LIB_M, y + MENU_ROW - 1, SCR_W - 2 * LIB_M, 1, 228);
		if (i == MI_REFRESH && i != menu_sel && menu_sel != MI_LIBRARY) gfx_fill(LIB_M, y + MENU_ROW - 1, SCR_W - 2 * LIB_M, 1, 228);
	}
}

// returns 1 if layout must be redone
static int menu_adjust(int d)
{
	switch (menu_sel) {
	case MI_SIZE: S.size = (S.size + d + NSIZES) % NSIZES; return 1;
	case MI_SPACING: S.spacing = (S.spacing + d + NSPACINGS) % NSPACINGS; return 1;
	case MI_MARGIN: S.margin = (S.margin + d + NMARGINS) % NMARGINS; return 1;
	case MI_ALIGN: S.justify = !S.justify; return 1;
	case MI_HYPH: S.hyphen = !S.hyphen; return 1;
	case MI_FONT: if (fonts_count() > 1) { S.fam = (S.fam + d + fonts_count()) % fonts_count(); return 1; } return 0;
	case MI_REFRESH: {
		static const int R[] = { 0, 1, 3, 6, 10, 20 };
		int k = 0;
		for (int i = 0; i < 6; i++) if (R[i] == S.refresh) k = i;
		k = (k + d + 6) % 6;
		S.refresh = R[k];
		return 0;
	}
	}
	return 0;
}

// ================================================================== contents
static int toc_sel, toc_page;
#define TOC_ROW 54
#define TOC_TOP 118
static int toc_rows(void) { return (SCR_H - 70 - TOC_TOP) / TOC_ROW; }
static int toc_count(void) { return book.ntoc ? book.ntoc : book.nspine; }
static int toc_spine(int i) { return book.ntoc ? book.toc[i].spine : i; }

static void toc_label(int i, char *buf, size_t n)
{
	if (book.ntoc) snprintf(buf, n, "%s", book.toc[i].title);
	else snprintf(buf, n, "Section %d", i + 1);
}

static int toc_current(void)
{
	int cur = 0;
	for (int i = 0; i < toc_count(); i++)
		if (toc_spine(i) <= chap_idx) cur = i;
	return cur;
}

static void draw_toc(void)
{
	gfx_clear(255);
	tracked_label(LIB_M, 46, "Contents", INK);
	float tw = SCR_W - 2 * LIB_M - 150;
	float w = gfx_text_w(UI, ST_IT, 15, book.title, 0);
	if (w > tw) w = tw;
	gfx_text_fit(UI, ST_IT, 15, SCR_W - LIB_M - w, 46, GRAY, book.title, tw);
	gfx_fill(LIB_M, 60, SCR_W - 2 * LIB_M, 1, INK);
	int rows = toc_rows();
	int cur = toc_current();
	char buf[300];
	for (int r = 0; r < rows; r++) {
		int i = toc_page * rows + r;
		if (i >= toc_count()) break;
		int y = TOC_TOP - 34 + r * TOC_ROW;
		if (i == toc_sel) draw_bar_marker(y, TOC_ROW);
		int depth = book.ntoc ? book.toc[i].depth : 0;
		if (depth > 3) depth = 3;
		toc_label(i, buf, sizeof buf);
		float x = LIB_M + depth * 22;
		gfx_text_fit(UI, i == cur ? ST_IT : 0, depth ? 18 : 20, x, y + 34, i == cur ? INK : (depth ? 50 : INK), buf, SCR_W - LIB_M - x - 30);
		if (i == cur) gfx_fill(SCR_W - LIB_M - 8, y + 22, 8, 8, INK);
	}
	int np = (toc_count() + rows - 1) / rows;
	if (np > 1) {
		snprintf(buf, sizeof buf, "%d / %d", toc_page + 1, np);
		float ww = gfx_text_w(UI, 0, 15, buf, 0.5f);
		gfx_text(UI, 0, 15, (SCR_W - ww) / 2, SCR_H - 26, GRAY, buf, 0.5f);
	}
}

// ================================================================== app
enum { SCR_LIBRARY, SCR_READER, SCR_MENU, SCR_TOC };
static int screen = SCR_LIBRARY;
static int turns;

static void present_full(void) { plat_present(0, 0, SCR_W, SCR_H, 1); turns = 0; }
static void present_partial(void) { plat_present(0, 0, SCR_W, SCR_H, 0); }

static void show_page(int force_flash)
{
	static int prev_img;
	draw_page();
	turns++;
	int img = page_has_image() || is_cover_chapter();
	int leaving_img = prev_img;
	prev_img = img;
	if (force_flash || img || leaving_img || (S.refresh == 0) || (S.refresh > 0 && turns >= S.refresh)) present_full();
	else present_partial();
}

static void toast(const char *msg)
{
	float w = gfx_text_w(UI, ST_IT, 18, msg, 0);
	int bw = (int)w + 48, bh = 50;
	int x = (SCR_W - bw) / 2, y = SCR_H / 2 - bh / 2;
	gfx_fill(x - 2, y - 2, bw + 4, bh + 4, INK);
	gfx_fill(x, y, bw, bh, 255);
	gfx_text(UI, ST_IT, 18, x + 24, y + 32, INK, msg, 0);
	plat_present(x - 2, y - 2, bw + 4, bh + 4, 0);
}

static int open_book(const char *path)
{
	if (book_open_ok) { save_position(); book_close(&book); book_open_ok = 0; }
	img_cache_clear();
	chapter_free(&chap);
	chap_idx = -1;
	stage("open book", path);
	toast("Opening\xE2\x80\xA6");
	if (!book_open(&book, path)) {
		book_close(&book);
		toast("Couldn\xE2\x80\x99t open this book");
		return 0;
	}
	book_open_ok = 1;
	int c = 0, off = 0;
	pos_load(path, &c, &off, NULL, NULL);
	if (c < 0 || c >= book.nspine) c = 0, off = 0;
	if (!load_chapter(c)) {
		off = 0;
		if (!load_chapter(0)) {
			book_close(&book);
			book_open_ok = 0;
			toast("Couldn\xE2\x80\x99t open this book");
			return 0;
		}
	}
	page = page_of_offset(off);
	return 1;
}

static void relayout_keep_position(void)
{
	int off = page_offset(page);
	layout_chapter();
	page = page_of_offset(off);
}

static void next_page(void)
{
	if (page + 1 < npages) { page++; show_page(0); return; }
	int c = chap_idx + 1;
	while (c < book.nspine) {
		if (load_chapter(c) && nlines > 0) { page = 0; show_page(0); return; }
		c++;
	}
	// end of book: reload the last chapter and stay
	load_chapter(book.nspine - 1);
	page = npages - 1;
	toast("The end");
}

static void prev_page(void)
{
	if (page > 0) { page--; show_page(0); return; }
	int c = chap_idx - 1;
	while (c >= 0) {
		if (load_chapter(c) && nlines > 0) { page = npages - 1; show_page(0); return; }
		c--;
	}
	load_chapter(0);
	page = 0;
}

static void enter_library(void)
{
	if (book_open_ok) { save_position(); book_close(&book); book_open_ok = 0; chapter_free(&chap); }
	lib_scan();
	lib_sel = 0;
	lib_page = 0;
	screen = SCR_LIBRARY;
	draw_library();
	present_full();
}

int main(int argc, char **argv)
{
	if (!plat_init(argc, argv)) return 1;
	snprintf(data_dir, sizeof data_dir, "%s", plat_data_dir());
	snprintf(state_dir, sizeof state_dir, "%s/state", data_dir);
	mkdir(state_dir, 0755);
	char p[1100], q[1100];
	snprintf(p, sizeof p, "%s/fonts", data_dir);
	stage("load fonts", p);
	if (!fonts_scan(p)) {
		fprintf(stderr, "folio: no fonts found in %s\n", p);
		plat_exit();
		return 1;
	}
	snprintf(p, sizeof p, "%s/hyph/hyph-en-us.pat.txt", data_dir);
	snprintf(q, sizeof q, "%s/hyph/hyph-en-us.hyp.txt", data_dir);
	stage("load hyphenation", p);
	hyph_load(p, q);
	stage("load settings", NULL);
	settings_load();

	enter_library();
	int running = 1;
	while (running) {
		int k = plat_wait_key();
		if (k == K_QUIT) break;
		if (k == K_HOME) {
			if (screen != SCR_LIBRARY) { enter_library(); continue; }
			break;
		}
		switch (screen) {
		case SCR_LIBRARY: {
			if (nlib == 0) {
				if (k == K_MENU || k == K_OK) { lib_scan(); draw_library(); present_full(); }
				break;
			}
			int hero = lib[0].started;
			int np = lib_pages(hero);
			int old = lib_sel, oldp = lib_page;
			if (k == K_DOWN) lib_sel = lib_sel + 1 < nlib ? lib_sel + 1 : lib_sel;
			else if (k == K_UP) lib_sel = lib_sel > 0 ? lib_sel - 1 : 0;
			else if (k == K_NEXT || k == K_RIGHT) {
				if (lib_page + 1 < np) {
					lib_page++;
					lib_sel = (hero ? 1 : 0) + rows_on(0, hero) + (lib_page - 1) * rows_on(1, hero);
				}
			} else if (k == K_PREV || k == K_LEFT) {
				if (lib_page > 0) {
					lib_page--;
					lib_sel = lib_page == 0 ? 0 : (hero ? 1 : 0) + rows_on(0, hero) + (lib_page - 1) * rows_on(1, hero);
				}
			} else if (k == K_OK) {
				if (open_book(lib[lib_sel].path)) {
					screen = SCR_READER;
					turns = 0;
					show_page(1);
				} else {
					draw_library();
					present_full();
				}
				break;
			} else if (k == K_MENU) {
				toast("Looking for books\xE2\x80\xA6");
				lib_scan();
				lib_sel = 0;
				lib_page = 0;
				draw_library();
				present_full();
				break;
			}
			lib_page = entry_page(lib_sel, hero);
			if (lib_sel != old || lib_page != oldp) {
				draw_library();
				if (lib_page != oldp) present_full();
				else present_partial();
			}
			break;
		}
		case SCR_READER:
			if (k == K_NEXT || k == K_RIGHT || k == K_DOWN) next_page();
			else if (k == K_PREV || k == K_LEFT || k == K_UP) prev_page();
			else if (k == K_MENU || k == K_OK || k == K_KB) {
				screen = SCR_MENU;
				menu_sel = 0;
				draw_page();
				draw_menu();
				plat_present(0, SCR_H - MENU_H, SCR_W, MENU_H, 0);
			} else if (k == K_BACK) enter_library();
			break;
		case SCR_MENU: {
			static int dirty;
			if (k == K_DOWN) menu_sel = (menu_sel + 1) % MI_COUNT;
			else if (k == K_UP) menu_sel = (menu_sel + MI_COUNT - 1) % MI_COUNT;
			else if (k == K_LEFT || k == K_PREV) dirty |= menu_adjust(-1);
			else if (k == K_RIGHT || k == K_NEXT) dirty |= menu_adjust(+1);
			else if (k == K_OK) {
				if (menu_sel == MI_TOC) {
					settings_save();
					if (dirty) { relayout_keep_position(); dirty = 0; }
					screen = SCR_TOC;
					toc_sel = toc_current();
					toc_page = toc_sel / toc_rows();
					draw_toc();
					present_full();
					break;
				}
				if (menu_sel == MI_LIBRARY) { settings_save(); dirty = 0; enter_library(); break; }
				if (menu_sel == MI_EXIT) { settings_save(); save_position(); running = 0; break; }
				dirty |= menu_adjust(+1);
			} else if (k == K_BACK || k == K_MENU || k == K_KB) {
				settings_save();
				screen = SCR_READER;
				if (dirty) { relayout_keep_position(); dirty = 0; }
				show_page(1);
				break;
			}
			draw_menu();
			plat_present(0, SCR_H - MENU_H, SCR_W, MENU_H, 0);
			break;
		}
		case SCR_TOC: {
			int rows = toc_rows(), n = toc_count();
			int oldp = toc_page;
			if (k == K_DOWN) toc_sel = toc_sel + 1 < n ? toc_sel + 1 : toc_sel;
			else if (k == K_UP) toc_sel = toc_sel > 0 ? toc_sel - 1 : 0;
			else if (k == K_NEXT || k == K_RIGHT) toc_sel = (toc_page + 1) * rows < n ? (toc_page + 1) * rows : toc_sel;
			else if (k == K_PREV || k == K_LEFT) toc_sel = toc_page > 0 ? (toc_page - 1) * rows : toc_sel;
			else if (k == K_OK) {
				if (load_chapter(toc_spine(toc_sel))) page = 0;
				screen = SCR_READER;
				show_page(1);
				break;
			} else if (k == K_BACK || k == K_MENU) {
				screen = SCR_READER;
				show_page(1);
				break;
			}
			toc_page = toc_sel / rows;
			draw_toc();
			if (toc_page != oldp) present_full();
			else present_partial();
			break;
		}
		}
	}
	if (book_open_ok) save_position();
	settings_save();
	plat_exit();
	return 0;
}
