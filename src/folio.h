// Folio — a small, good-looking EPUB reader for the Kindle 4 (non-touch).
#ifndef FOLIO_H
#define FOLIO_H

#include <stdint.h>
#include <stddef.h>

#define SCR_W 600
#define SCR_H 800

// The canvas: 8-bit grayscale, 0 = black, 255 = white.
extern uint8_t canvas[SCR_W * SCR_H];

// ---------------------------------------------------------------- diagnostics
// Breadcrumbs: the crash handler reports the last stage reached.
extern const char *g_stage;
extern char g_stage_arg[512];
void stage(const char *what, const char *arg);

// ---------------------------------------------------------------- platform
enum {
	K_NONE = 0,
	K_NEXT,   // page-forward buttons
	K_PREV,   // page-back buttons
	K_UP,
	K_DOWN,
	K_LEFT,
	K_RIGHT,
	K_OK,     // D-pad press
	K_MENU,
	K_BACK,
	K_HOME,
	K_KB,     // keyboard key
	K_QUIT,   // platform asks us to exit
};

int         plat_init(int argc, char **argv);
void        plat_present(int x, int y, int w, int h, int flash);
int         plat_wait_key(void);
void        plat_exit(void);
const char *plat_docs_dir(void);
const char *plat_data_dir(void);
int         plat_battery(void);  // percent, or -1

// ---------------------------------------------------------------- fonts
enum { ST_REG = 0, ST_IT = 1, ST_BOLD = 2, ST_BI = 3 };

int   fonts_scan(const char *dir);          // returns number of families
int   fonts_count(void);
const char *font_name(int fam);
float font_adv(int fam, int style, float px, uint32_t cp);
float font_kern(int fam, int style, float px, uint32_t a, uint32_t b);
int   font_has(int fam, int style, uint32_t cp);
float font_ascent(int fam, float px);
float font_descent(int fam, float px);       // negative
void  font_draw(int fam, int style, float px, uint32_t cp, int x, int baseline, uint8_t gray);

// ---------------------------------------------------------------- drawing
void  gfx_clear(uint8_t v);
void  gfx_fill(int x, int y, int w, int h, uint8_t v);
float gfx_text_w(int fam, int style, float px, const char *s, float tracking);
float gfx_text(int fam, int style, float px, float x, int baseline, uint8_t gray, const char *s, float tracking);
void  gfx_text_fit(int fam, int style, float px, float x, int baseline, uint8_t gray, const char *s, float maxw);
uint32_t utf8_next(const char **p);

// ---------------------------------------------------------------- hyphenation
int  hyph_load(const char *patfile, const char *excfile);
// word: lowercase ASCII letters, n chars. out[i]=1 if a break is allowed before char i.
void hyph_word(const char *word, int n, uint8_t *out);
int  hyph_ready(void);

// ---------------------------------------------------------------- books
typedef struct {
	uint32_t cp;
	uint8_t  st;   // ST_* bits
} Ch;

enum { B_P = 0, B_H1, B_H2, B_H3, B_HR, B_PRE, B_IMG };  // B_IMG: start = text position, len = index into Chapter.img
enum { BF_NOINDENT = 1, BF_CENTER = 2, BF_QUOTE = 4, BF_RIGHT = 8, BF_LIST = 16 };

typedef struct {
	uint8_t type, flags;
	int     start, len;
} Block;

typedef struct {
	Ch    *ch;
	int    nch, cap;
	Block *blk;
	int    nblk, bcap;
	char **img;     // zip paths of images referenced by B_IMG blocks
	short *imgw, *imgh;  // natural size, 0 = not probed yet, -1 = unreadable
	int    nimg;
} Chapter;

typedef struct {
	char title[256];
	int  spine;   // spine index
	int  depth;
} TocEntry;

typedef struct {
	char   path[1024];
	char   title[256];
	char   author[256];
	char   lang[16];
	int    is_txt;
	int    nspine;
	char **spine;        // zip paths
	size_t *spine_size;  // uncompressed size (weights for progress)
	size_t total_size;
	TocEntry *toc;
	int    ntoc;
	void  *zip;          // mz_zip_archive*
	char  *txt;          // for .txt books
	size_t txt_len;
	char   cover[512];   // cover image path (when the spine lacks a cover page)
} Book;

int  book_meta(const char *path, char *title, size_t tl, char *author, size_t al);  // quick, for the library
int  book_open(Book *b, const char *path);
void book_close(Book *b);
int  book_load_chapter(Book *b, int idx, Chapter *c);
void chapter_free(Chapter *c);
const char *book_chapter_title(Book *b, int idx);
unsigned char *book_read_file(Book *b, const char *zpath, size_t *len);  // malloc'd

// ---------------------------------------------------------------- images
int  img_probe(Book *b, const char *path, int *w, int *h);
// Decode, scale to dw x dh, dither to 16 greys and draw at (x, y). Returns 0 on failure.
int  img_draw(Book *b, const char *path, int x, int y, int dw, int dh);
void img_cache_clear(void);

#endif
