/*
 * magi.c: MAGI from Evangelion, a three-way random picker (SDL2, SDL2_ttf).
 * Licensed under the MIT license, see LICENSE.
 *
 * Usage: magi [-w] [-k] [-s speed] [word1 [word2 [word3]]]
 *   -w  windowed (default is fullscreen)
 *   -k  hide the cursor
 *   -s  pick speed, 1 is the original video timing (default 1.5)
 *   Words replace the panel names: 1 = MELCHIOR (bottom right),
 *   2 = BALTHASAR (top), 3 = CASPER (bottom left).
 *
 * Tap MAGI to pick. The three cores flicker like in the original while the
 * selector beeps, then lock. The chosen panel turns red and its name is
 * printed to stdout. A virus can corrupt a pick (35 % chance) or strike on its own
 * every 25 to 75 s while idle. It covers all three panels, leaves two
 * squares free, then frees itself.
 * Keys: i forces the virus, ESC quits. MAGI_DEBUG=1 prints click
 * coordinates. MAGI_FONT and MAGI_KANJI override the font files.
 */
#include <SDL.h>
#include <SDL_ttf.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define W 800			/* logical design size */
#define H 480
#define CELL 10			/* virus grid cell */
#define GW (W / CELL)
#define GH (H / CELL)
#define MAXBLK 700
#define RATE 44100
#define TAU 6.28318530718
#define PULSE_F 1706.35		/* selector sound, measured from the video */
#define PULSE_AMP 0.10f
#define VIRUS_PCT 35

/* arc4random_uniform on OpenBSD and glibc 2.36+, rand() elsewhere */
#if defined(__OpenBSD__)
#define HAVE_ARC4 1
#elif defined(__GLIBC__) && defined(__GLIBC_PREREQ)
#if __GLIBC_PREREQ(2, 36)
#define HAVE_ARC4 1
#endif
#endif
#ifdef HAVE_ARC4
#define RND(n) ((int)arc4random_uniform((n)))
#else
#define RND(n) (rand() % (n))
#endif

enum { TOP, LEFT, RIGHT, NP };

typedef struct { float x, y; } Pt;
typedef struct { SDL_Texture *t; int w, h; } Label;
typedef struct { int x, y, w, h; } Blk;

static const Pt poly_top[]   = { {280,110},{520,110},{520,210},{470,260},{330,260},{280,210} };
static const Pt poly_left[]  = { {20,270},{300,270},{360,330},{360,440},{20,440} };
static const Pt poly_right[] = { {780,270},{500,270},{440,330},{440,440},{780,440} };
static const Pt *poly[NP] = { poly_top, poly_left, poly_right };
static const int npts[NP] = { 6, 5, 5 };
static const int name_x[NP] = { 400, 190, 610 }, name_y[NP] = { 185, 355, 355 };
static const float name_w[NP] = { 216, 290, 290 };

static const SDL_Color ORANGE = { 255, 138, 26, 255 }, FRAME = { 200, 75, 22, 255 };
static const SDL_Color TICK = { 240, 100, 20, 255 }, BAND = { 0, 170, 90, 255 };
static const SDL_Color BOXTXT = { 120, 230, 120, 255 }, OKC = { 0, 200, 90, 255 };
static const SDL_Color BLACK = { 0, 0, 0, 255 }, BLUE = { 78, 170, 240, 255 };
static const SDL_Color RED = { 232, 36, 28, 255 };

static const char *latin_paths[] = {
	"/usr/local/share/fonts/noto/NotoSans-Regular.otf",
	"/usr/X11R6/lib/X11/fonts/TTF/DejaVuSans.ttf",
	"/usr/share/fonts/noto/NotoSans-Regular.ttf",
	"/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
	"/usr/share/fonts/TTF/DejaVuSans.ttf",
	"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", NULL };
static const char *cjk_paths[] = {
	"/usr/local/share/fonts/noto/NotoSansCJK-VF.otf.ttc",
	"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
	"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", NULL };
static const char *serif_paths[] = {
	"/usr/local/share/fonts/noto/NotoSerifCJK-VF.otf.ttc",
	"/usr/share/fonts/noto-cjk/NotoSerifCJK-Regular.ttc",
	"/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc",
	"/usr/local/share/fonts/noto/NotoSansCJK-VF.otf.ttc",
	"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
	"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc", NULL };

/* Audio. Two layers: a voice (tone or noise) and the selector pulses. */
static struct { double ph, st; float amp, h2; int noise, pos, len; } vo;
static struct { int on, pos, n; double ph; } pu;
static SDL_AudioDeviceID adev;
static float speed = 1.5f;		/* pick speed, 1 = video timing */

static void
audio_cb(void *ud, Uint8 *stream, int bytes)
{
	static Uint32 rng = 1;
	float *out = (float *)stream, s, p, e, t;
	int i, n = bytes / (int)sizeof(float), left;
	const int on = (int)(RATE * 0.21f / speed);	/* 0.21 s pulse at speed 1 */

	(void)ud;
	for (i = 0; i < n; i++) {
		s = p = 0.0f;
		if (vo.pos < vo.len) {
			left = vo.len - vo.pos;
			e = vo.pos < 352 ? vo.pos / 352.0f : 1.0f;
			if (left < 1764 && left / 1764.0f < e)
				e = left / 1764.0f;
			t = (float)vo.ph;
			if (vo.noise) {
				rng = rng * 1103515245U + 12345U;
				s = ((rng >> 16) & 0x7fff) / 16384.0f - 1.0f;
			} else
				s = sinf(t) + vo.h2 * sinf(2.0f * t);
			s *= vo.amp * e;
			vo.ph += vo.st;
			if (vo.ph > TAU)
				vo.ph -= TAU;
			vo.pos++;
		}
		if (pu.on) {
			/* gaps start at 80 ms and grow 15 ms per pulse */
			int gap = (int)(RATE * (80 + 15 * (pu.n > 12 ? 12 : pu.n)) /
			    1000.0f / speed);

			if (pu.pos < on) {
				left = on - pu.pos;
				e = pu.pos < 220 ? pu.pos / 220.0f : 1.0f;
				if (left < 220 && left / 220.0f < e)
					e = left / 220.0f;
				t = (float)pu.ph;
				p = PULSE_AMP * e * (0.089f * sinf(t) +
				    sinf(2.0f * t) + 0.25f * sinf(3.0f * t)) /
				    1.3f;
				pu.ph += TAU * PULSE_F / RATE;
				if (pu.ph > TAU)
					pu.ph -= TAU;
			}
			if (++pu.pos >= on + gap) {
				pu.pos = 0;
				pu.n++;
			}
		}
		out[i] = s + p;
	}
}

static void
audio_init(void)
{
	SDL_AudioSpec w;

	if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0)
		return;
	SDL_memset(&w, 0, sizeof w);
	w.freq = RATE;
	w.format = AUDIO_F32SYS;
	w.channels = 1;
	w.samples = 1024;
	w.callback = audio_cb;
	adev = SDL_OpenAudioDevice(NULL, 0, &w, NULL, 0);
	if (adev == 0)
		fprintf(stderr, "magi: no audio (%s)\n", SDL_GetError());
	else
		SDL_PauseAudioDevice(adev, 0);
}

static void
voice(double f, int ms, float amp, float h2, int noise)
{
	if (!adev)
		return;
	SDL_LockAudioDevice(adev);
	vo.ph = 0;
	vo.st = TAU * f / RATE;
	vo.amp = amp;
	vo.h2 = h2;
	vo.noise = noise;
	vo.pos = 0;
	vo.len = RATE / 1000 * ms;
	SDL_UnlockAudioDevice(adev);
}

static void
pulses(int on)
{
	if (!adev)
		return;
	SDL_LockAudioDevice(adev);
	pu.on = on;
	pu.pos = pu.n = 0;
	pu.ph = 0;
	SDL_UnlockAudioDevice(adev);
}

/* Drawing. Native resolution. S: scale, OX/OY: margin, T1/T2: line widths. */
static float S = 1.0f;
static int OX, OY, T1 = 1, T2 = 2, TB = 7;

static int px(float x) { return OX + (int)(x * S + 0.5f); }
static int py(float y) { return OY + (int)(y * S + 0.5f); }

static void
fillrect(SDL_Renderer *r, int x0, int y0, int x1, int y1)
{
	SDL_Rect d = { x0, y0, x1 - x0, y1 - y0 };

	if (d.w > 0 && d.h > 0)
		SDL_RenderFillRect(r, &d);
}

static void
setcol(SDL_Renderer *r, SDL_Color c)
{
	SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

/* Slanted line with smoothed edges (pixel coordinates). */
static void
aa_line(SDL_Renderer *r, float x0, float y0, float x1, float y1, float w,
    SDL_Color c)
{
	static const int idx[18] = {
		0, 1, 5,  0, 5, 4,  1, 2, 6,  1, 6, 5,  2, 3, 7,  2, 7, 6 };
	static const Uint8 alpha[4] = { 0, 255, 255, 0 };
	float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
	float hw = w / 2.0f, nx, ny, o[4];
	SDL_Vertex v[8];
	int i;

	if (len < 0.5f)
		return;
	nx = -dy / len;
	ny = dx / len;
	o[0] = -(hw + 1.0f);
	o[1] = -hw;
	o[2] = hw;
	o[3] = hw + 1.0f;
	for (i = 0; i < 4; i++) {
		v[i].position.x = x0 + nx * o[i];
		v[i].position.y = y0 + ny * o[i];
		v[i + 4].position.x = x1 + nx * o[i];
		v[i + 4].position.y = y1 + ny * o[i];
		v[i].color = v[i + 4].color = c;
		v[i].color.a = v[i + 4].color.a = alpha[i];
		v[i].tex_coord.x = v[i].tex_coord.y = 0;
		v[i + 4].tex_coord.x = v[i + 4].tex_coord.y = 0;
	}
	SDL_RenderGeometry(r, NULL, v, 8, idx, 18);
}

/* Line in logical coordinates, width t. Straight lines are exact
 * rectangles, slanted ones are smoothed. */
static void
line(SDL_Renderer *r, float x0, float y0, float x1, float y1, int t,
    SDL_Color c)
{
	int ax = px(x0), ay = py(y0), bx = px(x1), by = py(y1), h = t / 2;

	setcol(r, c);
	if (ax == bx)
		fillrect(r, ax - h, (ay < by ? ay : by) - h, ax - h + t,
		    (ay < by ? by : ay) - h + t);
	else if (ay == by)
		fillrect(r, (ax < bx ? ax : bx) - h, ay - h,
		    (ax < bx ? bx : ax) - h + t, ay - h + t);
	else
		aa_line(r, (float)ax, (float)ay, (float)bx, (float)by,
		    (float)t, c);
}

static void
rect_outline(SDL_Renderer *r, float x, float y, float w, float h, int t,
    SDL_Color c)
{
	int x0 = px(x), y0 = py(y), x1 = px(x + w), y1 = py(y + h);

	setcol(r, c);
	fillrect(r, x0, y0, x1, y0 + t);
	fillrect(r, x0, y1 - t, x1, y1);
	fillrect(r, x0, y0, x0 + t, y1);
	fillrect(r, x1 - t, y0, x1, y1);
}

static void
band(SDL_Renderer *r, float x0, float x1, float y, int t, SDL_Color c)
{
	setcol(r, c);
	fillrect(r, px(x0), py(y), px(x1), py(y) + t);
}

/* Filled convex polygon; slanted edges are smoothed. */
static void
fill_poly(SDL_Renderer *r, const Pt *p, int n, SDL_Color col)
{
	SDL_Vertex v[8];
	int idx[18], i, j;

	for (i = 0; i < n; i++) {
		v[i].position.x = (float)px(p[i].x);
		v[i].position.y = (float)py(p[i].y);
		v[i].color = col;
		v[i].tex_coord.x = v[i].tex_coord.y = 0;
	}
	for (i = 1; i < n - 1; i++) {
		idx[3 * (i - 1)] = 0;
		idx[3 * (i - 1) + 1] = i;
		idx[3 * (i - 1) + 2] = i + 1;
	}
	SDL_RenderGeometry(r, NULL, v, n, idx, 3 * (n - 2));
	for (i = 0; i < n; i++) {
		j = (i + 1) % n;
		if (v[i].position.x != v[j].position.x &&
		    v[i].position.y != v[j].position.y)
			aa_line(r, v[i].position.x, v[i].position.y,
			    v[j].position.x, v[j].position.y, (float)T1, col);
	}
}

/* Text */
static TTF_Font *
open_font(const char *env, const char **paths, int size)
{
	const char *e = getenv(env);
	TTF_Font *f = e != NULL ? TTF_OpenFont(e, (int)(size * S + 0.5f)) : NULL;
	int i;

	for (i = 0; f == NULL && paths[i] != NULL; i++)
		f = TTF_OpenFont(paths[i], (int)(size * S + 0.5f));
	if (f == NULL)
		fprintf(stderr, "magi: font not found (%s)\n", env);
	else
		TTF_SetFontStyle(f, TTF_STYLE_BOLD);
	return f;
}

static Label
mk_label(SDL_Renderer *r, TTF_Font *f, const char *s, SDL_Color c)
{
	Label l = { NULL, 0, 0 };
	SDL_Surface *sf = f != NULL ? TTF_RenderUTF8_Blended(f, s, c) : NULL;

	if (sf != NULL) {
		l.t = SDL_CreateTextureFromSurface(r, sf);
		l.w = sf->w;
		l.h = sf->h;
		SDL_FreeSurface(sf);
	}
	return l;
}

/* Shrinks the text until it fits maxw. Kanji and kana use the CJK font. */
static Label
fit_label(SDL_Renderer *r, const char *s, SDL_Color c, float maxw, int size)
{
	const char *p;
	int cjk = 0;
	Label l = { NULL, 0, 0 };
	TTF_Font *f;

	for (p = s; *p; p++)
		if ((unsigned char)*p >= 0xE3 && (unsigned char)*p <= 0xE9)
			cjk = 1;
	for (; size >= 10; size -= 2) {
		f = cjk ? open_font("MAGI_KANJI", cjk_paths, size) :
		    open_font("MAGI_FONT", latin_paths, size);
		l = mk_label(r, f, s, c);
		if (f != NULL)
			TTF_CloseFont(f);
		if (l.t == NULL || l.w <= maxw * S)
			break;
		SDL_DestroyTexture(l.t);
		l.t = NULL;
	}
	return l;
}

/* x, y are logical; the text itself is not scaled. */
static void
put_label(SDL_Renderer *r, const Label *l, float x, float y, int center)
{
	SDL_Rect d = { px(x), py(y), l->w, l->h };

	if (l->t == NULL)
		return;
	if (center) {
		d.x -= l->w / 2;
		d.y -= l->h / 2;
	}
	SDL_RenderCopy(r, l->t, NULL, &d);
}

/* Green double-border box with text, on the right. */
static void
status_box(SDL_Renderer *r, const Label *l)
{
	float w = l->w / S + 26.0f, h = l->h / S + 12.0f;
	float x = 653.0f - w / 2.0f, y = 179.0f - h / 2.0f;

	rect_outline(r, x, y, w, h, T1, OKC);
	rect_outline(r, x + 4.0f, y + 4.0f, w - 8.0f, h - 8.0f, T1, OKC);
	put_label(r, l, 653.0f, 179.0f, 1);
}

/* Virus. Red blocks of different sizes cover the three panels. */
static unsigned char valid[GW * GH];	/* cell lies fully inside a panel */
static Blk blk[MAXBLK];
static int nblk, cover, lo, hi;		/* blk[lo..hi) is drawn */
static int cum[MAXBLK + 1];		/* cumulative area: pacing follows area */
static const unsigned char sz[][2] = {	/* width, height in cells: 20 to 100 px */
	{2,2},{3,2},{3,3},{4,3},{4,4},{5,3},{6,3},{5,5},
	{8,2},{10,2},{3,6},{2,8},{6,6},{8,4},{7,5},{9,3} };

static int
inside(const Pt *p, int n, float x, float y)
{
	int i, pos = 0, neg = 0;

	for (i = 0; i < n; i++) {
		const Pt *a = &p[i], *b = &p[(i + 1) % n];
		float c = (b->x - a->x) * (y - a->y) - (b->y - a->y) * (x - a->x);

		pos += c > 0;
		neg += c < 0;
	}
	return !(pos && neg);
}

static void
grid_init(void)
{
	int cx, cy, k;
	float x, y;

	for (cy = 0; cy < GH; cy++)
		for (cx = 0; cx < GW; cx++) {
			x = (float)(cx * CELL);
			y = (float)(cy * CELL);
			for (k = 0; k < NP; k++)
				if (inside(poly[k], npts[k], x, y) &&
				    inside(poly[k], npts[k], x + CELL, y) &&
				    inside(poly[k], npts[k], x, y + CELL) &&
				    inside(poly[k], npts[k], x + CELL, y + CELL))
					valid[cy * GW + cx] = 1;
		}
}

/* Random size, shrunk until it fits valid, free cells. */
static int
fit(int cx, int cy, const unsigned char *used, int *pw, int *ph)
{
	int s = RND((int)(sizeof sz / sizeof sz[0]));
	int w = sz[s][0], h = sz[s][1], x, y, ok;

	for (;;) {
		ok = cx + w <= GW && cy + h <= GH;
		for (y = cy; ok && y < cy + h; y++)
			for (x = cx; x < cx + w; x++)
				if (!valid[y * GW + x] || used[y * GW + x]) {
					ok = 0;
					break;
				}
		if (ok || (w == 1 && h == 1))
			break;
		if (w >= h && w > 1)
			w--;
		else
			h--;
	}
	*pw = w;
	*ph = h;
	return w * h;
}

/* Builds the block mosaic and shuffles it. The two smallest blocks
 * (area of 4 or more) go last and stay free. */
static void
tile(void)
{
	static unsigned char used[GW * GH];
	int cx, cy, x, y, a, w, h, bw, bh, best, i, j, k;
	Blk t;

	memset(used, 0, sizeof used);
	nblk = 0;
	for (cy = 0; cy < GH; cy++)
		for (cx = 0; cx < GW; cx++) {
			if (!valid[cy * GW + cx] || used[cy * GW + cx] ||
			    nblk >= MAXBLK)
				continue;
			best = 0;
			bw = bh = 1;
			for (a = 0; a < 8; a++)	/* keep the largest of 8 candidates */
				if (fit(cx, cy, used, &w, &h) > best) {
					best = w * h;
					bw = w;
					bh = h;
				}
			for (y = cy; y < cy + bh; y++)
				for (x = cx; x < cx + bw; x++)
					used[y * GW + x] = 1;
			blk[nblk].x = cx;
			blk[nblk].y = cy;
			blk[nblk].w = bw;
			blk[nblk++].h = bh;
		}
	for (i = nblk - 1; i > 0; i--) {
		j = RND(i + 1);
		t = blk[i];
		blk[i] = blk[j];
		blk[j] = t;
	}
	/* tiny blocks (diagonal edges) are revealed last */
	for (i = j = 0; i < nblk; i++)
		if (blk[i].w * blk[i].h > 2) {
			t = blk[i];
			blk[i] = blk[j];
			blk[j++] = t;
		}
	/* the 2 smallest blocks of area 4 or more stay free (last in order) */
	for (k = 1; k <= 2 && k <= nblk; k++) {
		for (j = -1, i = 0; i <= nblk - k; i++) {
			a = blk[i].w * blk[i].h;
			if (a >= 4 && (j < 0 || a < blk[j].w * blk[j].h))
				j = i;
		}
		if (j < 0)
			j = 0;
		t = blk[j];
		blk[j] = blk[nblk - k];
		blk[nblk - k] = t;
	}
	cover = nblk > 2 ? nblk - 2 : nblk;
	lo = hi = 0;
	for (i = 0; i < nblk; i++)
		cum[i + 1] = cum[i] + blk[i].w * blk[i].h;
}

/* Pick. The cores flicker at random, then lock on the chosen one. */
static int sel, win_i, taint;		/* 0 idle, 1 spinning, 2 done, 3 waiting for the virus */
static Uint32 sel_t0, lock_ms, vat;	/* start time, lock time, virus time (0 = none) */
static int lit[NP];
static Uint32 flip[NP];

/* Time until a core flips: lit 70 to 260 ms, dark 50 to 230 ms (measured). */
static Uint32
flip_in(int on)
{
	return (Uint32)(((on ? 70 : 50) + RND(on ? 190 : 180)) / speed);
}

static void
pick_start(Uint32 now, int allow_virus)
{
	int i;

	sel = 1;
	sel_t0 = now;
	win_i = RND(NP);
	taint = 0;
	vat = allow_virus && RND(100) < VIRUS_PCT ?
	    lock_ms * (25 + RND(45)) / 100 : 0;
	for (i = 0; i < NP; i++) {
		lit[i] = RND(2);
		flip[i] = now + flip_in(lit[i]);
	}
	pulses(1);
}

/* Program */
int
main(int argc, char *argv[])
{
	static const char *info[3][5] = {
		{ "CODE : 378", "FILE:MAGI_SYS", "EXTENTION:2026", "EX_MODE:OFF", "PRIORITY:AAA" },
		{ "CODE : 263", "FILE:MAGI_SYS", "EXTENTION:2004", "EX_MODE:OFF", "PRIORITY:AAA" },
		{ "CODE : 666", "FILE:B_DANANG", "EXTENTION:4096", "EX_MODE:DRIVE", "PRIORITY:+++" } };
	static const int arg_panel[3] = { RIGHT, TOP, LEFT };	/* words 1, 2, 3 */
	const char *names[NP] = { "BALTHASAR\xC2\xB7" "2", "CASPER\xC2\xB7" "3",
	    "MELCHIOR\xC2\xB7" "1" };
	SDL_Window *win;
	SDL_Renderer *ren;
	SDL_DisplayMode dm;
	TTF_Font *fk, *fb, *fc, *fi, *fm;
	Label l_prop, l_res, l_fw, l_ok, l_delib, l_repair, l_magi;
	Label l_info[3][5], l_name[NP];
	int windowed = 0, kiosk = 0, nc = 0, running = 1, force = 0, debug;
	int ow = W, oh = H, ww = W, wh = H, a, i, j;
	int inf = 0;		/* virus: 0 none, 1 spreading, 2 holding, 3 clearing */
	Uint32 inf_t0 = 0, inf_next, tk = 0;

	for (a = 1; a < argc; a++)
		if (!strcmp(argv[a], "-w"))
			windowed = 1;
		else if (!strcmp(argv[a], "-k"))
			kiosk = 1;
		else if (!strcmp(argv[a], "-s") && a + 1 < argc) {
			speed = (float)atof(argv[++a]);
			if (speed < 0.25f)
				speed = 0.25f;
			if (speed > 8.0f)
				speed = 8.0f;
		}
		else if (argv[a][0] != '-' && nc < 3)
			names[arg_panel[nc++]] = argv[a];
	debug = getenv("MAGI_DEBUG") != NULL;
	/* video: 8 pulses (0.21 s on, gap 80 ms + 15 ms per pulse), cut at 0.12 s */
	for (i = 0, lock_ms = 120; i < 8; i++)
		lock_ms += 290 + 15 * (Uint32)i;
	lock_ms = (Uint32)(lock_ms / speed);
#ifndef HAVE_ARC4
	srand((unsigned)time(NULL));
#endif

	if (SDL_Init(SDL_INIT_VIDEO) != 0) {
		fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
		return 1;
	}
	TTF_Init();
	audio_init();
	/* fullscreen: ask for the exact desktop size */
	if (!windowed && SDL_GetDesktopDisplayMode(0, &dm) == 0) {
		ww = dm.w;
		wh = dm.h;
	}
	win = SDL_CreateWindow("MAGI", SDL_WINDOWPOS_CENTERED,
	    SDL_WINDOWPOS_CENTERED, ww, wh,
	    windowed ? SDL_WINDOW_SHOWN : SDL_WINDOW_FULLSCREEN_DESKTOP);
	if (win == NULL) {
		fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
		return 1;
	}
	ren = SDL_CreateRenderer(win, -1,
	    SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
	if (ren == NULL)
		ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
	if (ren == NULL) {
		fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
		return 1;
	}
	SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
	if (kiosk)
		SDL_ShowCursor(SDL_DISABLE);

	SDL_GetRendererOutputSize(ren, &ow, &oh);
	S = (float)ow / W < (float)oh / H ? (float)ow / W : (float)oh / H;
	OX = (int)((ow - W * S) / 2.0f);
	OY = (int)((oh - H * S) / 2.0f);
	T1 = S < 1.5f ? 1 : (int)(S + 0.5f);
	T2 = 2 * T1;
	TB = (int)(7 * S + 0.5f);
	if (TB < 3)
		TB = 3;
	grid_init();

	fk = open_font("MAGI_KANJI", serif_paths, 56);
	fb = open_font("MAGI_KANJI", serif_paths, 30);
	fc = open_font("MAGI_FONT", latin_paths, 30);
	fi = open_font("MAGI_FONT", latin_paths, 14);
	fm = open_font("MAGI_FONT", latin_paths, 18);
	l_prop = mk_label(ren, fk, "提訴", ORANGE);
	l_res = mk_label(ren, fk, "決議", ORANGE);
	l_fw = mk_label(ren, fk, "防壁展開", ORANGE);
	l_ok = mk_label(ren, fb, "承認", BOXTXT);
	l_delib = mk_label(ren, fb, "審議中", BOXTXT);
	l_repair = mk_label(ren, fb, "修復作業中", BOXTXT);
	l_magi = mk_label(ren, fm, "MAGI", ORANGE);
	for (i = 0; i < 3; i++)
		for (j = 0; j < 5; j++)
			l_info[i][j] = mk_label(ren, j ? fi : fc, info[i][j], ORANGE);
	for (i = 0; i < NP; i++)
		l_name[i] = fit_label(ren, names[i], BLACK, name_w[i], 24);
	inf_next = SDL_GetTicks() + 15000 + (Uint32)(RND(25000));

	while (running) {
		SDL_Event e;
		Uint32 now = SDL_GetTicks(), el = now - inf_t0;
		const Label *rhead = &l_res, *box = NULL;
		int hl = -1, set = 0, show[NP];

		while (SDL_PollEvent(&e)) {
			if (e.type == SDL_QUIT || (e.type == SDL_KEYDOWN &&
			    e.key.keysym.sym == SDLK_ESCAPE))
				running = 0;
			else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_i)
				force = 1;
			else if (e.type == SDL_MOUSEBUTTONDOWN) {
				/* window to pixels to logical, using current sizes */
				float lx, ly;

				SDL_GetWindowSize(win, &ww, &wh);
				SDL_GetRendererOutputSize(ren, &ow, &oh);
				lx = ((float)e.button.x * ow / (ww ? ww : 1) - OX) / S;
				ly = ((float)e.button.y * oh / (wh ? wh : 1) - OY) / S;
				if (debug)
					fprintf(stderr, "click %d,%d, logical %.0f,%.0f (S=%.2f)\n",
					    e.button.x, e.button.y, lx, ly, S);
				if ((lx - 400) * (lx - 400) + (ly - 300) * (ly - 300) <= 48 * 48 &&
				    !inf && sel != 1 && sel != 3) {
					pick_start(now, 1);
				}
			}
		}

		/* flicker the cores until the pulses end, then lock */
		if (sel == 1) {
			for (i = 0; i < NP; i++)
				while (now >= flip[i]) {
					lit[i] = !lit[i];
					flip[i] += flip_in(lit[i]);
				}
			if (vat && !inf && now - sel_t0 >= vat) {
				taint = 1;
				vat = 0;
				inf = 1;
				inf_t0 = now;
				tile();
			}
			if (now - sel_t0 >= lock_ms) {
				pulses(0);	/* locks */
				if (taint)
					sel = 3;
				else {
					sel = 2;
					voice(1264.0, 1210, 0.35f, 0.045f, 0);
					puts(names[win_i]);
					fflush(stdout);
				}
			}
		}
		if (!inf && sel == 0 && (force || now >= inf_next)) {
			force = 0;
			inf = 1;
			inf_t0 = now;
			tile();
		}

		/* virus: spreads 2.8 s, holds 1.2 s, clears 0.9 s */
		if (inf == 1) {
			while (hi < cover && cum[hi + 1] <= (long)cum[cover] * (long)el / 2800)
				hi++;
			if (now - tk >= 60) {
				tk = now;
				voice(1.0, 45, 0.10f, 0, 1);
			}
			if (el >= 2800) {
				inf = 2;
				hi = cover;
				voice(150.0, 700, 0.35f, 0.5f, 0);
			}
		} else if (inf == 2) {
			if (el >= 4000) {
				inf = 3;
				voice(600.0, 120, 0.30f, 0, 0);
			}
		} else if (inf == 3) {
			while (lo < hi && cum[lo + 1] <= (long)cum[hi] * (long)(el - 4000) / 900)
				lo++;
			if (el >= 4900) {
				inf = lo = hi = 0;
				inf_next = now + 25000 + (Uint32)(RND(50000));
				voice(1000.0, 70, 0.30f, 0, 0);
			}
		}
		if (sel == 3 && !inf)		/* pick voided: run it again */
			pick_start(now, 0);

		/* what to show */
		for (i = 0; i < NP; i++)
			show[i] = sel == 1 ? lit[i] : 1;
		if (sel == 2)
			hl = win_i;
		if (inf >= 2) {
			set = 2;
			rhead = &l_fw;
			box = &l_repair;
		} else if (inf == 1 || sel == 1 || sel == 3) {
			set = inf == 1;
			box = &l_delib;
		} else if (sel == 2)
			box = &l_ok;

		SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
		SDL_RenderClear(ren);
		rect_outline(ren, 6, 6, W - 12, H - 12, T1, FRAME);
		rect_outline(ren, 11, 11, W - 22, H - 22, T1, FRAME);
		rect_outline(ren, 24, 104, 246, 150, T1, FRAME);
		rect_outline(ren, 530, 104, 246, 150, T1, FRAME);
		put_label(ren, &l_prop, 36, 14, 0);
		put_label(ren, rhead, 544, 14, 0);
		band(ren, 24, 776, 88, T2, BAND);
		band(ren, 24, 776, 94, T2, BAND);
		put_label(ren, &l_info[set][0], 36, 104, 0);
		for (i = 1; i < 5; i++)
			put_label(ren, &l_info[set][i], 36, 146 + 18 * (i - 1), 0);

		/* bars bridging the three gaps between the cores */
		line(ren, 325, 255, 305, 275, TB, TICK);
		line(ren, 475, 255, 495, 275, TB, TICK);
		line(ren, 360, 340, 440, 340, TB, TICK);
		for (i = 0; i < NP; i++)
			if (show[i])
				fill_poly(ren, poly[i], npts[i],
				    i == hl ? RED : BLUE);
		setcol(ren, RED);
		for (i = lo; i < hi; i++)
			fillrect(ren, px((float)(blk[i].x * CELL)),
			    py((float)(blk[i].y * CELL)),
			    px((float)((blk[i].x + blk[i].w) * CELL)),
			    py((float)((blk[i].y + blk[i].h) * CELL)));
		for (i = 0; i < NP; i++)
			if (show[i])
				put_label(ren, &l_name[i], (float)name_x[i],
				    (float)name_y[i], 1);

		put_label(ren, &l_magi, 400, 306, 1);
		if (box != NULL)
			status_box(ren, box);

		SDL_RenderPresent(ren);
		SDL_Delay(4);
	}
	if (adev)
		SDL_CloseAudioDevice(adev);
	SDL_DestroyRenderer(ren);
	SDL_DestroyWindow(win);
	TTF_Quit();
	SDL_Quit();
	return 0;
}
