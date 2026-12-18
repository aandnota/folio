// EPUB / plain-text loading and XHTML -> styled text blocks.
#include "folio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include "miniz.h"

// ------------------------------------------------------------------ tiny XML lexer
enum { TK_END = 0, TK_TEXT, TK_TAG };
typedef struct {
	int kind;
	const char *s;    // text, or tag local name
	int len;
	const char *attrs;
	int alen;
	int close, self;
} Tok;

typedef struct {
	const char *p, *end;
} Lex;

static int lex_next(Lex *L, Tok *t)
{
	memset(t, 0, sizeof *t);
	for (;;) {
		if (L->p >= L->end) return TK_END;
		if (*L->p != '<') {
			const char *s = L->p;
			while (L->p < L->end && *L->p != '<') L->p++;
			t->kind = TK_TEXT;
			t->s = s;
			t->len = (int)(L->p - s);
			return TK_TEXT;
		}
		// markup
		if (L->end - L->p >= 4 && !memcmp(L->p, "<!--", 4)) {
			const char *e = strstr(L->p + 4, "-->");
			L->p = e && e < L->end ? e + 3 : L->end;
			continue;
		}
		if (L->end - L->p >= 9 && !memcmp(L->p, "<![CDATA[", 9)) {
			const char *s = L->p + 9;
			const char *e = strstr(s, "]]>");
			if (!e || e > L->end) e = L->end;
			L->p = e + 3 > L->end ? L->end : e + 3;
			t->kind = TK_TEXT;
			t->s = s;
			t->len = (int)(e - s);
			return TK_TEXT;
		}
		if (L->p[1] == '?' || L->p[1] == '!') {
			const char *e = memchr(L->p, '>', (size_t)(L->end - L->p));
			L->p = e ? e + 1 : L->end;
			continue;
		}
		const char *q = L->p + 1;
		if (*q == '/') { t->close = 1; q++; }
		const char *ns = q;
		while (q < L->end && !isspace((unsigned char)*q) && *q != '>' && *q != '/') q++;
		const char *ne = q;
		// local name (strip namespace prefix)
		const char *colon = memchr(ns, ':', (size_t)(ne - ns));
		if (colon) ns = colon + 1;
		t->s = ns;
		t->len = (int)(ne - ns);
		const char *as = q;
		char quote = 0;
		while (q < L->end) {
			if (quote) { if (*q == quote) quote = 0; }
			else if (*q == '"' || *q == '\'') quote = *q;
			else if (*q == '>') break;
			q++;
		}
		t->attrs = as;
		t->alen = (int)(q - as);
		if (t->alen > 0 && as[t->alen - 1] == '/') { t->self = 1; t->alen--; }
		L->p = q < L->end ? q + 1 : L->end;
		t->kind = TK_TAG;
		return TK_TAG;
	}
}

static int tag_is(const Tok *t, const char *name)
{
	size_t n = strlen(name);
	return t->kind == TK_TAG && (size_t)t->len == n && !strncasecmp(t->s, name, n);
}

// Find attribute by local name; copies raw value into out. Returns 1 if found.
static int attr_get(const Tok *t, const char *name, char *out, size_t osz)
{
	const char *p = t->attrs, *e = t->attrs + t->alen;
	size_t nl = strlen(name);
	while (p < e) {
		while (p < e && isspace((unsigned char)*p)) p++;
		const char *ks = p;
		while (p < e && *p != '=' && !isspace((unsigned char)*p)) p++;
		const char *ke = p;
		while (p < e && isspace((unsigned char)*p)) p++;
		if (p >= e || *p != '=') continue;
		p++;
		while (p < e && isspace((unsigned char)*p)) p++;
		char q = (p < e && (*p == '"' || *p == '\'')) ? *p++ : 0;
		const char *vs = p;
		while (p < e && (q ? *p != q : !isspace((unsigned char)*p))) p++;
		const char *ve = p;
		if (q && p < e) p++;
		const char *c = memchr(ks, ':', (size_t)(ke - ks));
		const char *lk = c ? c + 1 : ks;
		if ((size_t)(ke - lk) == nl && !strncasecmp(lk, name, nl)) {
			size_t n = (size_t)(ve - vs);
			if (n >= osz) n = osz - 1;
			memcpy(out, vs, n);
			out[n] = 0;
			return 1;
		}
		// full name match too (e.g. "epub:type" given as name)
		if ((size_t)(ke - ks) == nl && !strncasecmp(ks, name, nl)) {
			size_t n = (size_t)(ve - vs);
			if (n >= osz) n = osz - 1;
			memcpy(out, vs, n);
			out[n] = 0;
			return 1;
		}
	}
	return 0;
}

// ------------------------------------------------------------------ entities / utf-8
static const struct { const char *n; uint32_t c; } ents[] = {
	{ "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
	{ "nbsp", 0xA0 }, { "shy", 0xAD }, { "mdash", 0x2014 }, { "ndash", 0x2013 },
	{ "hellip", 0x2026 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "ldquo", 0x201C },
	{ "rdquo", 0x201D }, { "laquo", 0xAB }, { "raquo", 0xBB }, { "copy", 0xA9 },
	{ "reg", 0xAE }, { "trade", 0x2122 }, { "deg", 0xB0 }, { "middot", 0xB7 },
	{ "bull", 0x2022 }, { "times", 0xD7 }, { "eacute", 0xE9 }, { "egrave", 0xE8 },
	{ "ecirc", 0xEA }, { "euml", 0xEB }, { "aacute", 0xE1 }, { "agrave", 0xE0 },
	{ "acirc", 0xE2 }, { "auml", 0xE4 }, { "aring", 0xE5 }, { "aelig", 0xE6 },
	{ "ccedil", 0xE7 }, { "iacute", 0xED }, { "icirc", 0xEE }, { "iuml", 0xEF },
	{ "ntilde", 0xF1 }, { "oacute", 0xF3 }, { "ocirc", 0xF4 }, { "ouml", 0xF6 },
	{ "oslash", 0xF8 }, { "uacute", 0xFA }, { "ucirc", 0xFB }, { "uuml", 0xFC },
	{ "szlig", 0xDF }, { "Eacute", 0xC9 }, { "Aacute", 0xC1 }, { "Ouml", 0xD6 },
	{ "Uuml", 0xDC }, { "Auml", 0xC4 }, { "thinsp", 0x2009 }, { "ensp", 0x2002 },
	{ "emsp", 0x2003 }, { "sect", 0xA7 }, { "para", 0xB6 }, { "pound", 0xA3 },
	{ "euro", 0x20AC }, { "frac12", 0xBD }, { "frac14", 0xBC }, { "frac34", 0xBE },
	{ "iexcl", 0xA1 }, { "iquest", 0xBF }, { "oelig", 0x153 }, { "OElig", 0x152 },
	{ "dagger", 0x2020 }, { "Dagger", 0x2021 }, { "prime", 0x2032 }, { "Prime", 0x2033 },
	{ "zwnj", 0x200C }, { "zwj", 0x200D }, { "lsaquo", 0x2039 }, { "rsaquo", 0x203A },
};

// Decode one char at *pp (handles entities and UTF-8; invalid bytes as Latin-1).
static uint32_t decode_char(const char **pp, const char *end)
{
	const unsigned char *p = (const unsigned char *)*pp;
	if (*p == '&') {
		const char *s = (const char *)p + 1;
		const char *semi = memchr(s, ';', (size_t)(end - s) < 12 ? (size_t)(end - s) : 12);
		if (semi) {
			uint32_t c = 0;
			if (*s == '#') {
				if (s[1] == 'x' || s[1] == 'X') c = (uint32_t)strtoul(s + 2, NULL, 16);
				else c = (uint32_t)strtoul(s + 1, NULL, 10);
			} else {
				for (size_t i = 0; i < sizeof ents / sizeof ents[0]; i++)
					if ((size_t)(semi - s) == strlen(ents[i].n) && !strncmp(s, ents[i].n, (size_t)(semi - s))) {
						c = ents[i].c;
						break;
					}
			}
			if (c) {
				*pp = semi + 1;
				return c;
			}
		}
		*pp = (const char *)p + 1;
		return '&';
	}
	uint32_t c = *p;
	int n = 0;
	if (c >= 0xF0 && c < 0xF8) { n = 3; c &= 7; }
	else if (c >= 0xE0) { n = 2; c &= 15; }
	else if (c >= 0xC0) { n = 1; c &= 31; }
	else if (c >= 0x80) { *pp = (const char *)p + 1; return c; }  // stray byte → Latin-1
	if (n) {
		if ((const char *)p + n >= end) { *pp = end; return 0xFFFD; }
		for (int i = 1; i <= n; i++) {
			if ((p[i] & 0xC0) != 0x80) { *pp = (const char *)p + 1; return *p; }
			c = (c << 6) | (p[i] & 63);
		}
	}
	*pp = (const char *)p + n + 1;
	return c;
}

static void decode_text(const char *s, int len, char *out, size_t osz)
{
	const char *e = s + len;
	size_t o = 0;
	int sp = 1;
	while (s < e && o + 5 < osz) {
		uint32_t c = decode_char(&s, e);
		if (c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == 0xA0) {
			if (!sp) out[o++] = ' ';
			sp = 1;
			continue;
		}
		if (c == '\'' && o && out[o - 1] != ' ') c = 0x2019;  // typographic apostrophe
		sp = 0;
		if (c < 0x80) out[o++] = (char)c;
		else if (c < 0x800) { out[o++] = (char)(0xC0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
		else if (c < 0x10000) {
			out[o++] = (char)(0xE0 | (c >> 12));
			out[o++] = (char)(0x80 | ((c >> 6) & 63));
			out[o++] = (char)(0x80 | (c & 63));
		} else {
			out[o++] = (char)(0xF0 | (c >> 18));
			out[o++] = (char)(0x80 | ((c >> 12) & 63));
			out[o++] = (char)(0x80 | ((c >> 6) & 63));
			out[o++] = (char)(0x80 | (c & 63));
		}
	}
	while (o && out[o - 1] == ' ') o--;
	out[o] = 0;
}

// Collect the decoded text inside the current element (until its close tag).
static void element_text(Lex *L, const char *name, char *out, size_t osz)
{
	char buf[2048];
	size_t bl = 0;
	Tok t;
	int depth = 0;
	while (lex_next(L, &t)) {
		if (t.kind == TK_TEXT) {
			size_t n = (size_t)t.len;
			if (bl + n >= sizeof buf) n = sizeof buf - bl - 1;
			memcpy(buf + bl, t.s, n);
			bl += n;
			if (bl < sizeof buf - 1) buf[bl++] = ' ';
		} else if (tag_is(&t, name)) {
			if (t.close) { if (depth-- == 0) break; }
			else if (!t.self) depth++;
		}
	}
	decode_text(buf, (int)bl, out, osz);
}

// ------------------------------------------------------------------ paths
static void url_decode(char *s)
{
	char *o = s;
	for (; *s; s++) {
		if (*s == '%' && isxdigit((unsigned char)s[1]) && isxdigit((unsigned char)s[2])) {
			char h[3] = { s[1], s[2], 0 };
			*o++ = (char)strtol(h, NULL, 16);
			s += 2;
		} else *o++ = *s;
	}
	*o = 0;
}

// base: directory prefix ("OEBPS/" or ""), href relative → out (fragment stripped)
static void resolve(const char *base, const char *href, char *out, size_t osz)
{
	char tmp[1024];
	snprintf(tmp, sizeof tmp, "%s%s", href[0] == '/' ? "" : base, href[0] == '/' ? href + 1 : href);
	char *h = strchr(tmp, '#');
	if (h) *h = 0;
	url_decode(tmp);
	// normalise ./ and ../
	char *seg[64];
	int ns = 0;
	char *save = NULL;
	for (char *s = strtok_r(tmp, "/", &save); s && ns < 64; s = strtok_r(NULL, "/", &save)) {
		if (!strcmp(s, ".")) continue;
		if (!strcmp(s, "..")) { if (ns) ns--; continue; }
		seg[ns++] = s;
	}
	out[0] = 0;
	for (int i = 0; i < ns; i++) {
		if (i) strncat(out, "/", osz - strlen(out) - 1);
		strncat(out, seg[i], osz - strlen(out) - 1);
	}
}

static void dir_of(const char *path, char *out, size_t osz)
{
	snprintf(out, osz, "%s", path);
	char *s = strrchr(out, '/');
	if (s) s[1] = 0;
	else out[0] = 0;
}

static char *zip_read(mz_zip_archive *z, const char *name, size_t *len)
{
	size_t n = 0;
	char *d = mz_zip_reader_extract_file_to_heap(z, name, &n, 0);
	if (!d) {
		// case-insensitive fallback
		int idx = mz_zip_reader_locate_file(z, name, NULL, 0);
		if (idx >= 0) d = mz_zip_reader_extract_to_heap(z, (mz_uint)idx, &n, 0);
	}
	if (!d) return NULL;
	char *r = realloc(d, n + 1);
	if (!r) { mz_free(d); return NULL; }
	r[n] = 0;
	if (len) *len = n;
	return r;
}

static int ends_with(const char *s, const char *suf)
{
	size_t a = strlen(s), b = strlen(suf);
	return a >= b && !strcasecmp(s + a - b, suf);
}

// ------------------------------------------------------------------ metadata
static int find_opf(mz_zip_archive *z, char *opf, size_t osz)
{
	char *c = zip_read(z, "META-INF/container.xml", NULL);
	if (!c) return 0;
	Lex L = { c, c + strlen(c) };
	Tok t;
	int ok = 0;
	while (lex_next(&L, &t))
		if (tag_is(&t, "rootfile") && attr_get(&t, "full-path", opf, osz)) { ok = 1; break; }
	free(c);
	if (ok) url_decode(opf);
	return ok;
}

static void opf_meta(const char *opf, char *title, size_t tl, char *author, size_t al, char *lang, size_t ll)
{
	Lex L = { opf, opf + strlen(opf) };
	Tok t;
	if (title) title[0] = 0;
	if (author) author[0] = 0;
	if (lang) lang[0] = 0;
	while (lex_next(&L, &t)) {
		if (t.kind != TK_TAG || t.close) continue;
		if (tag_is(&t, "title") && title && !title[0]) element_text(&L, "title", title, tl);
		else if (tag_is(&t, "creator") && author && !author[0]) element_text(&L, "creator", author, al);
		else if (tag_is(&t, "language") && lang && !lang[0]) element_text(&L, "language", lang, ll);
		else if (tag_is(&t, "manifest")) break;
	}
}

static void title_from_filename(const char *path, char *title, size_t tl)
{
	const char *b = strrchr(path, '/');
	b = b ? b + 1 : path;
	snprintf(title, tl, "%s", b);
	char *dot = strrchr(title, '.');
	if (dot) *dot = 0;
	for (char *p = title; *p; p++)
		if (*p == '_') *p = ' ';
}

int book_meta(const char *path, char *title, size_t tl, char *author, size_t al)
{
	title[0] = author[0] = 0;
	if (ends_with(path, ".txt")) {
		title_from_filename(path, title, tl);
		return 1;
	}
	mz_zip_archive z;
	memset(&z, 0, sizeof z);
	if (!mz_zip_reader_init_file(&z, path, 0)) {
		title_from_filename(path, title, tl);
		return 0;
	}
	char opfp[512];
	int ok = 0;
	if (find_opf(&z, opfp, sizeof opfp)) {
		char *opf = zip_read(&z, opfp, NULL);
		if (opf) {
			opf_meta(opf, title, tl, author, al, NULL, 0);
			free(opf);
			ok = 1;
		}
	}
	mz_zip_reader_end(&z);
	if (!title[0]) title_from_filename(path, title, tl);
	return ok;
}

// ------------------------------------------------------------------ open
typedef struct {
	char id[128];
	char href[512];
	char type[64];
	char props[64];
} Item;

static void toc_add(Book *b, const char *title, const char *zpath, int depth)
{
	int sp = -1;
	for (int i = 0; i < b->nspine; i++)
		if (b->spine[i] && !strcmp(b->spine[i], zpath)) { sp = i; break; }
	if (sp < 0 || !title[0]) return;
	b->toc = realloc(b->toc, sizeof(TocEntry) * (size_t)(b->ntoc + 1));
	TocEntry *e = &b->toc[b->ntoc++];
	snprintf(e->title, sizeof e->title, "%s", title);
	e->spine = sp;
	e->depth = depth;
}

static void parse_nav(Book *b, const char *doc, const char *base)
{
	Lex L = { doc, doc + strlen(doc) };
	Tok t;
	int in_toc = 0, depth = 0, navdepth = 0;
	char buf[512], href[512], zp[1024];
	while (lex_next(&L, &t)) {
		if (t.kind != TK_TAG) continue;
		if (tag_is(&t, "nav")) {
			if (t.close) {
				if (in_toc && --navdepth == 0) break;
				continue;
			}
			char ty[64] = "";
			attr_get(&t, "type", ty, sizeof ty);
			if (strstr(ty, "toc")) in_toc = 1;
			if (in_toc) navdepth++;
			continue;
		}
		if (!in_toc) continue;
		if (tag_is(&t, "ol")) depth += t.close ? -1 : 1;
		else if (tag_is(&t, "a") && !t.close && attr_get(&t, "href", href, sizeof href)) {
			element_text(&L, "a", buf, sizeof buf);
			resolve(base, href, zp, sizeof zp);
			toc_add(b, buf, zp, depth > 0 ? depth - 1 : 0);
		}
	}
}

static void parse_ncx(Book *b, const char *doc, const char *base)
{
	Lex L = { doc, doc + strlen(doc) };
	Tok t;
	int depth = 0;
	char label[512] = "", src[512], zp[1024];
	while (lex_next(&L, &t)) {
		if (t.kind != TK_TAG) continue;
		if (tag_is(&t, "navPoint")) depth += t.close ? -1 : 1;
		else if (tag_is(&t, "text") && !t.close) element_text(&L, "text", label, sizeof label);
		else if (tag_is(&t, "content") && !t.close && attr_get(&t, "src", src, sizeof src)) {
			resolve(base, src, zp, sizeof zp);
			toc_add(b, label, zp, depth > 0 ? depth - 1 : 0);
			label[0] = 0;
		}
	}
}

static int open_txt(Book *b, const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) return 0;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	b->txt = malloc((size_t)n + 1);
	if (fread(b->txt, 1, (size_t)n, f) != (size_t)n) n = 0;
	b->txt[n] = 0;
	b->txt_len = (size_t)n;
	fclose(f);
	b->is_txt = 1;
	title_from_filename(path, b->title, sizeof b->title);
	// split into ~48 KB pseudo-chapters at paragraph boundaries
	size_t pos = 0;
	while (pos < b->txt_len) {
		size_t end = pos + 48 * 1024;
		if (end >= b->txt_len) end = b->txt_len;
		else {
			const char *s = strstr(b->txt + end, "\n\n");
			if (!s) s = strchr(b->txt + end, '\n');
			end = s ? (size_t)(s - b->txt) + 1 : b->txt_len;
		}
		b->spine = realloc(b->spine, sizeof(char *) * (size_t)(b->nspine + 1));
		b->spine_size = realloc(b->spine_size, sizeof(size_t) * (size_t)(b->nspine + 1));
		b->spine[b->nspine] = NULL;
		b->spine_size[b->nspine] = end - pos;
		b->nspine++;
		pos = end;
	}
	b->total_size = b->txt_len;
	return b->nspine > 0;
}

int book_open(Book *b, const char *path)
{
	memset(b, 0, sizeof *b);
	snprintf(b->path, sizeof b->path, "%s", path);
	if (ends_with(path, ".txt")) return open_txt(b, path);

	mz_zip_archive *z = calloc(1, sizeof *z);
	if (!mz_zip_reader_init_file(z, path, 0)) { free(z); return 0; }
	b->zip = z;
	char opfp[512], base[512];
	if (!find_opf(z, opfp, sizeof opfp)) return 0;
	dir_of(opfp, base, sizeof base);
	char *opf = zip_read(z, opfp, NULL);
	if (!opf) return 0;
	opf_meta(opf, b->title, sizeof b->title, b->author, sizeof b->author, b->lang, sizeof b->lang);
	if (!b->title[0]) title_from_filename(path, b->title, sizeof b->title);

	Item *items = NULL;
	int nitems = 0;
	char tocid[128] = "", coverid[128] = "";
	Lex L = { opf, opf + strlen(opf) };
	Tok t;
	while (lex_next(&L, &t)) {
		if (t.kind != TK_TAG || t.close) continue;
		if (tag_is(&t, "item")) {
			items = realloc(items, sizeof(Item) * (size_t)(nitems + 1));
			Item *it = &items[nitems++];
			memset(it, 0, sizeof *it);
			attr_get(&t, "id", it->id, sizeof it->id);
			char href[512] = "";
			attr_get(&t, "href", href, sizeof href);
			resolve(base, href, it->href, sizeof it->href);
			attr_get(&t, "media-type", it->type, sizeof it->type);
			attr_get(&t, "properties", it->props, sizeof it->props);
		} else if (tag_is(&t, "meta")) {
			char nm[64] = "";
			if (attr_get(&t, "name", nm, sizeof nm) && !strcasecmp(nm, "cover"))
				attr_get(&t, "content", coverid, sizeof coverid);
		} else if (tag_is(&t, "spine")) {
			attr_get(&t, "toc", tocid, sizeof tocid);
		} else if (tag_is(&t, "itemref")) {
			char idref[128] = "", lin[16] = "";
			attr_get(&t, "idref", idref, sizeof idref);
			attr_get(&t, "linear", lin, sizeof lin);
			for (int i = 0; i < nitems; i++) {
				if (strcmp(items[i].id, idref)) continue;
				if (!strstr(items[i].type, "html") && !strstr(items[i].type, "xml")) break;
				b->spine = realloc(b->spine, sizeof(char *) * (size_t)(b->nspine + 1));
				b->spine_size = realloc(b->spine_size, sizeof(size_t) * (size_t)(b->nspine + 1));
				b->spine[b->nspine] = strdup(items[i].href);
				mz_zip_archive_file_stat st;
				int fi = mz_zip_reader_locate_file(z, items[i].href, NULL, 0);
				size_t sz = 1;
				if (fi >= 0 && mz_zip_reader_file_stat(z, (mz_uint)fi, &st)) sz = (size_t)st.m_uncomp_size;
				b->spine_size[b->nspine] = sz ? sz : 1;
				b->total_size += b->spine_size[b->nspine];
				b->nspine++;
				break;
			}
		}
	}
	free(opf);

	// Cover: if the book names a cover image that none of its first pages shows,
	// add a synthetic cover page at the front.
	for (int i = 0; i < nitems && !b->cover[0]; i++)
		if (strstr(items[i].props, "cover-image") || (coverid[0] && !strcmp(items[i].id, coverid)))
			if (strstr(items[i].type, "image/") && !strstr(items[i].type, "svg"))
				snprintf(b->cover, sizeof b->cover, "%s", items[i].href);
	if (b->cover[0] && b->nspine) {
		const char *bn = strrchr(b->cover, '/');
		bn = bn ? bn + 1 : b->cover;
		int shown = 0;
		for (int i = 0; i < b->nspine && i < 3 && !shown; i++) {
			char *d = zip_read(z, b->spine[i], NULL);
			if (d) {
				// match the file name, raw or %-encoded spaces aside
				if (strstr(d, bn)) shown = 1;
				free(d);
			}
		}
		if (!shown) {
			b->spine = realloc(b->spine, sizeof(char *) * (size_t)(b->nspine + 1));
			b->spine_size = realloc(b->spine_size, sizeof(size_t) * (size_t)(b->nspine + 1));
			memmove(b->spine + 1, b->spine, sizeof(char *) * (size_t)b->nspine);
			memmove(b->spine_size + 1, b->spine_size, sizeof(size_t) * (size_t)b->nspine);
			b->spine[0] = strdup("\x01" "cover");
			b->spine_size[0] = 1;
			b->total_size += 1;
			b->nspine++;
		}
	}

	// table of contents: EPUB3 nav first, then NCX
	for (int i = 0; i < nitems && !b->ntoc; i++) {
		if (!strstr(items[i].props, "nav")) continue;
		char *d = zip_read(z, items[i].href, NULL);
		if (d) {
			char nb[512];
			dir_of(items[i].href, nb, sizeof nb);
			parse_nav(b, d, nb);
			free(d);
		}
	}
	for (int i = 0; i < nitems && !b->ntoc; i++) {
		if (strcmp(items[i].id, tocid) && !strstr(items[i].type, "ncx")) continue;
		char *d = zip_read(z, items[i].href, NULL);
		if (d) {
			char nb[512];
			dir_of(items[i].href, nb, sizeof nb);
			parse_ncx(b, d, nb);
			free(d);
		}
	}
	free(items);
	return b->nspine > 0;
}

void book_close(Book *b)
{
	if (b->zip) {
		mz_zip_reader_end(b->zip);
		free(b->zip);
	}
	for (int i = 0; i < b->nspine; i++) free(b->spine[i]);
	free(b->spine);
	free(b->spine_size);
	free(b->toc);
	free(b->txt);
	memset(b, 0, sizeof *b);
}

const char *book_chapter_title(Book *b, int idx)
{
	const char *best = NULL;
	for (int i = 0; i < b->ntoc; i++) {
		if (b->toc[i].spine == idx) return b->toc[i].title;
		if (b->toc[i].spine < idx) best = b->toc[i].title;
	}
	return best ? best : b->title;
}

// ------------------------------------------------------------------ chapter builder
typedef struct {
	Chapter *c;
	int open;          // a block is in progress
	Block cur;
	int pend_space;
	int it, bold, skip, pre, quote, center, list;
	int hlevel;
	int prev_heading;  // previous block was a heading / break → no indent
	uint32_t prev;
	uint8_t pflags;    // flags from the current <p class=...>
} P;

void chapter_free(Chapter *c)
{
	for (int i = 0; i < c->nimg; i++) free(c->img[i]);
	free(c->img);
	free(c->imgw);
	free(c->imgh);
	free(c->ch);
	free(c->blk);
	memset(c, 0, sizeof *c);
}

static void push_ch(Chapter *c, uint32_t cp, uint8_t st)
{
	if (c->nch == c->cap) {
		c->cap = c->cap ? c->cap * 2 : 4096;
		c->ch = realloc(c->ch, sizeof(Ch) * (size_t)c->cap);
	}
	c->ch[c->nch].cp = cp;
	c->ch[c->nch].st = st;
	c->nch++;
}

static void push_blk(Chapter *c, Block b)
{
	if (c->nblk == c->bcap) {
		c->bcap = c->bcap ? c->bcap * 2 : 256;
		c->blk = realloc(c->blk, sizeof(Block) * (size_t)c->bcap);
	}
	c->blk[c->nblk++] = b;
}

static int is_scene_break(const Ch *s, int n)
{
	int stars = 0;
	if (n > 12 || n == 0) return 0;
	for (int i = 0; i < n; i++) {
		uint32_t c = s[i].cp;
		if (c == '*' || c == 0x2042 || c == 0x2022 || c == '#' || c == '~' || c == 0xB7) stars++;
		else if (c != ' ') return 0;
	}
	return stars > 0;
}

static void end_block(P *p)
{
	if (!p->open) return;
	Chapter *c = p->c;
	while (c->nch > p->cur.start && (c->ch[c->nch - 1].cp == ' ' || c->ch[c->nch - 1].cp == '\n')) c->nch--;
	p->cur.len = c->nch - p->cur.start;
	p->open = 0;
	p->pend_space = 0;
	if (p->cur.len <= 0) return;
	if (p->cur.type == B_P && is_scene_break(c->ch + p->cur.start, p->cur.len)) {
		c->nch = p->cur.start;
		p->cur.type = B_HR;
		p->cur.len = 0;
	}
	if (p->prev_heading && p->cur.type == B_P) p->cur.flags |= BF_NOINDENT;
	push_blk(c, p->cur);
	p->prev_heading = (p->cur.type != B_P && p->cur.type != B_PRE) || (p->cur.flags & BF_CENTER);
}

static void begin_block(P *p)
{
	if (p->open) return;
	memset(&p->cur, 0, sizeof p->cur);
	p->cur.start = p->c->nch;
	p->cur.type = p->hlevel == 1 ? B_H1 : p->hlevel == 2 ? B_H2 : p->hlevel >= 3 ? B_H3 : p->pre ? B_PRE : B_P;
	p->cur.flags = p->pflags;
	if (p->quote) p->cur.flags |= BF_QUOTE;
	if (p->center) p->cur.flags |= BF_CENTER;
	if (p->list) p->cur.flags |= BF_LIST | BF_NOINDENT;
	p->open = 1;
	p->pend_space = 0;
	p->prev = ' ';
}

static void add_cp(P *p, uint32_t c)
{
	if (p->skip) return;
	if (c == '\r') return;
	if (!p->pre && (c == ' ' || c == '\n' || c == '\t' || c == 0x200B)) {
		if (p->open && p->c->nch > p->cur.start) p->pend_space = 1;
		return;
	}
	if (p->pre && c == '\t') c = ' ';
	begin_block(p);
	uint8_t st = (uint8_t)((p->it ? ST_IT : 0) | (p->bold ? ST_BOLD : 0));
	if (p->pend_space) {
		push_ch(p->c, ' ', st);
		p->prev = ' ';
		p->pend_space = 0;
	}
	// typographer's quotes
	if (c == '"' || c == '\'') {
		uint32_t pv = p->prev;
		int open = pv == ' ' || pv == '\n' || pv == '(' || pv == '[' || pv == 0x2014 || pv == 0x2013 ||
			   pv == 0x201C || pv == 0x2018;
		if (c == '"') c = open ? 0x201C : 0x201D;
		else c = open ? 0x2018 : 0x2019;
	}
	push_ch(p->c, c, st);
	p->prev = c;
}

static void add_text(P *p, const char *s, int len)
{
	const char *e = s + len;
	while (s < e) add_cp(p, decode_char(&s, e));
}

static int is_block_tag(const Tok *t)
{
	static const char *bt[] = { "p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "li", "blockquote",
				    "section", "article", "header", "footer", "aside", "figure", "figcaption",
				    "dt", "dd", "tr", "td", "th", "pre", "table", "ul", "ol", "body", "center",
				    "address", "dl", "main", "nav", NULL };
	for (int i = 0; bt[i]; i++)
		if (tag_is(t, bt[i])) return 1;
	return 0;
}

static void parse_html(Chapter *c, const char *html, size_t len, const char *base)
{
	P p;
	memset(&p, 0, sizeof p);
	p.c = c;
	p.prev_heading = 1;
	Lex L = { html, html + len };
	Tok t;
	int hstack[16], hsp = 0;
	while (lex_next(&L, &t)) {
		if (t.kind == TK_TEXT) {
			add_text(&p, t.s, t.len);
			continue;
		}
		if ((tag_is(&t, "style") || tag_is(&t, "script")) && !t.close && !t.self) {
			// raw text: jump straight to the closing tag
			const char *q = L.p;
			const char *want = tag_is(&t, "style") ? "</style" : "</script";
			size_t wl = strlen(want);
			while (q < L.end && !(q + wl <= L.end && !strncasecmp(q, want, wl))) q++;
			L.p = q;
			continue;
		}
		if (tag_is(&t, "style") || tag_is(&t, "script")) continue;
		if (tag_is(&t, "head") ||
		    tag_is(&t, "title")) {
			if (!t.self) p.skip += t.close ? -1 : 1;
			if (p.skip < 0) p.skip = 0;
			continue;
		}
		if (p.skip) continue;
		if (tag_is(&t, "i") || tag_is(&t, "em") || tag_is(&t, "cite") || tag_is(&t, "var") || tag_is(&t, "dfn")) {
			if (!t.self) p.it += t.close ? -1 : 1;
			if (p.it < 0) p.it = 0;
			continue;
		}
		if (tag_is(&t, "b") || tag_is(&t, "strong")) {
			if (!t.self) p.bold += t.close ? -1 : 1;
			if (p.bold < 0) p.bold = 0;
			continue;
		}
		if (tag_is(&t, "br")) {
			if (p.open && c->nch > p.cur.start) {
				push_ch(c, '\n', 0);
				p.pend_space = 0;
				p.prev = ' ';
			}
			continue;
		}
		if (tag_is(&t, "hr")) {
			end_block(&p);
			Block hb = { B_HR, 0, c->nch, 0 };
			push_blk(c, hb);
			p.prev_heading = 1;
			continue;
		}
		if ((tag_is(&t, "img") || tag_is(&t, "image")) && !t.close) {
			char src[512] = "", zp[1024];
			if (!attr_get(&t, "src", src, sizeof src)) attr_get(&t, "href", src, sizeof src);
			if (!src[0] || !strncmp(src, "data:", 5) || !strncmp(src, "http", 4)) continue;
			resolve(base, src, zp, sizeof zp);
			// the same image twice in a row (img + svg fallback) only once
			if (c->nimg && c->nblk && c->blk[c->nblk - 1].type == B_IMG && !strcmp(c->img[c->nimg - 1], zp)) continue;
			end_block(&p);
			c->img = realloc(c->img, sizeof(char *) * (size_t)(c->nimg + 1));
			c->imgw = realloc(c->imgw, sizeof(short) * (size_t)(c->nimg + 1));
			c->imgh = realloc(c->imgh, sizeof(short) * (size_t)(c->nimg + 1));
			c->img[c->nimg] = strdup(zp);
			c->imgw[c->nimg] = c->imgh[c->nimg] = 0;
			Block ib = { B_IMG, 0, c->nch, c->nimg };  // len holds the image index
			push_blk(c, ib);
			c->nimg++;
			p.prev_heading = 1;
			continue;
		}
		if (is_block_tag(&t)) {
			end_block(&p);
			// inline styles never legitimately span block boundaries
			if (!tag_is(&t, "blockquote") && !tag_is(&t, "div") && !tag_is(&t, "body") && !tag_is(&t, "section")) p.it = p.bold = 0;
			if (t.self) continue;
			int lvl = 0;
			if (t.len == 2 && (t.s[0] == 'h' || t.s[0] == 'H') && t.s[1] >= '1' && t.s[1] <= '6') lvl = t.s[1] - '0';
			if (lvl) {
				if (!t.close) {
					if (hsp < 16) hstack[hsp++] = p.hlevel;
					p.hlevel = lvl;
				} else {
					p.hlevel = hsp ? hstack[--hsp] : 0;
				}
			}
			if (tag_is(&t, "blockquote")) p.quote += t.close ? -1 : 1;
			if (tag_is(&t, "pre")) p.pre += t.close ? -1 : 1;
			if (tag_is(&t, "center")) p.center += t.close ? -1 : 1;
			if (tag_is(&t, "li")) p.list = !t.close;
			if (p.quote < 0) p.quote = 0;
			if (p.pre < 0) p.pre = 0;
			if (p.center < 0) p.center = 0;
			p.pflags = 0;
			if (!t.close) {
				char cls[256] = "", sty[256] = "";
				attr_get(&t, "class", cls, sizeof cls);
				attr_get(&t, "style", sty, sizeof sty);
				for (char *q = cls; *q; q++) *q = (char)tolower((unsigned char)*q);
				if (strstr(cls, "center") || strstr(sty, "center")) p.pflags |= BF_CENTER;
				if (strstr(cls, "right") || strstr(sty, "text-align: right") || strstr(sty, "text-align:right"))
					p.pflags |= BF_RIGHT;
				if (strstr(cls, "noindent") || strstr(cls, "no-indent") || strstr(cls, "first") ||
				    strstr(sty, "indent: 0") || strstr(sty, "indent:0"))
					p.pflags |= BF_NOINDENT;
			}
			continue;
		}
	}
	end_block(&p);
}

static void parse_txt(Chapter *c, const char *s, size_t len)
{
	// paragraph = blank-line separated if the text has blank lines, else one per line
	int blank = 0;
	for (size_t i = 0; i + 1 < len && !blank; i++)
		if (s[i] == '\n' && (s[i + 1] == '\n' || (s[i + 1] == '\r' && i + 2 < len && s[i + 2] == '\n'))) blank = 1;
	P p;
	memset(&p, 0, sizeof p);
	p.c = c;
	int linelen = 0;
	const char *e = s + len;
	while (s < e) {
		uint32_t cp = decode_char(&s, e);
		if (cp == '\r') continue;
		if (cp == '\n') {
			if (!blank) { end_block(&p); p.prev_heading = 0; linelen = 0; continue; }
			// look ahead for a blank line
			const char *q = s;
			while (q < e && (*q == ' ' || *q == '\r' || *q == '\t')) q++;
			if (q < e && *q == '\n') {
				end_block(&p);
				p.prev_heading = 0;
				s = q + 1;
				linelen = 0;
				continue;
			}
			// short lines are deliberate (verse, addresses): keep the break
			if (linelen > 0 && linelen < 52 && p.open) {
				push_ch(c, '\n', 0);
				p.pend_space = 0;
				p.prev = ' ';
			} else add_cp(&p, ' ');
			linelen = 0;
			continue;
		}
		linelen++;
		add_cp(&p, cp);
	}
	end_block(&p);
}

int book_load_chapter(Book *b, int idx, Chapter *c)
{
	memset(c, 0, sizeof *c);
	if (idx < 0 || idx >= b->nspine) return 0;
	if (b->is_txt) {
		size_t off = 0;
		for (int i = 0; i < idx; i++) off += b->spine_size[i];
		parse_txt(c, b->txt + off, b->spine_size[idx]);
		return 1;
	}
	if (b->spine[idx][0] == '\x01') {
		// synthetic cover page
		c->img = malloc(sizeof(char *));
		c->imgw = calloc(1, sizeof(short));
		c->imgh = calloc(1, sizeof(short));
		c->img[0] = strdup(b->cover);
		c->nimg = 1;
		Block ib = { B_IMG, 0, 0, 0 };  // len = image 0
		push_blk(c, ib);
		return 1;
	}
	size_t n = 0;
	char *html = zip_read(b->zip, b->spine[idx], &n);
	if (!html) return 0;
	char base[512];
	dir_of(b->spine[idx], base, sizeof base);
	parse_html(c, html, n, base);
	free(html);
	return 1;
}

unsigned char *book_read_file(Book *b, const char *zpath, size_t *len)
{
	if (!b->zip) return NULL;
	return (unsigned char *)zip_read(b->zip, zpath, len);
}
