/*
 * A window for one program, in C: what Wayland, the keyboard and the fonts need. What any
 * of it is for is decided on the LOGIC 66 side.
 *
 * As in the compositor, everything that happens is written down, and tw_next hands it over
 * one thing at a time, in order.
 */
#ifndef MONDAS_WINDOW_H
#define MONDAS_WINDOW_H

#include <errno.h>
#include <fcntl.h>
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include <linux/input-event-codes.h>
#include <locale.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

#include "made/tablet-v2.h"
#include "made/xdg-shell.h"
#include "made/cursor-shape-v1.h"
#include "made/fractional-scale-v1.h"
#include "made/primary-selection-unstable-v1.h"
#include "made/viewporter.h"
#include "made/xdg-decoration-unstable-v1.h"

#include "../wc/tube.h"
#include "pictures.h"
#include "shapes.h"

/* ---- What has happened ---- */

struct news {
    struct news *after;
    int what;                           /* a position of NEWS                */
    char name[64], typed[16];           /* a key, and what it writes         */
    long held;                          /* 1 for Shift, 2 Alt, 4 Ctrl, 8 Super */
    long column, line, button, number;
    long inside;                        /* which of the programs inside      */
    char *data;                         /* what was pasted                   */
    long length;
};

static struct news *first_news, *last_news, now;

static struct news *tell(int what)
{
    struct news *n = calloc(1, sizeof *n);
    if (!n) {
        l66_refuse("Memory. None left");
        return &now;
    }
    n->what = what;
    *(last_news ? &last_news->after : &first_news) = n;
    return last_news = n;
}

static long milliseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ---- What there is ---- */

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct wl_seat *seat;
static struct wl_keyboard *keyboard;
static struct wl_pointer *pointer;
static struct wl_surface *surface;
static struct xdg_wm_base *shell;
static struct xdg_surface *role;
static struct xdg_toplevel *window;
static struct wp_viewporter *viewporter;
static struct wp_viewport *viewport;
static struct wp_fractional_scale_manager_v1 *scales;
static struct wp_cursor_shape_manager_v1 *shapes;
static struct wp_cursor_shape_device_v1 *shape;
static struct zxdg_decoration_manager_v1 *trims;
static struct wl_data_device_manager *copies;
static struct wl_data_device *copier;
static struct zwp_primary_selection_device_manager_v1 *primaries;
static struct zwp_primary_selection_device_v1 *primary;

static uint32_t serial;                 /* of the last thing the person did   */
static double scale = 1;                /* how many dots make one of the desktop's */
static int wide, high;                  /* the window, in the desktop's own measure */
static bool configured, wants_drawing, waits_for_frame;
static long wanted_since;

/* ---- Lettering ---- */

enum { STRONG = 1, SLOPING = 2 };

static FT_Library library;
static FT_Face own[2];                  /* ours, and ours when bold           */
static FT_Face other[24];               /* those that have what ours hasn't   */
static int others;
static int size_asked = 20;             /* in the desktop's measure           */
static int dots, cell_wide, cell_high, edge;    /* in the screen's dots       */

struct drawn {                          /* a character, as light              */
    uint32_t c;
    uint8_t look, places;
    uint8_t *ink, *glow;                /* wide * cell_high, with `edge` more at each side */
    int wide;
};
enum { MOST_DRAWN = 8192 };             /* a power of two, and never half full */
static struct drawn drawn[MOST_DRAWN];
static int drawn_now;

static bool use_fonts(const char *plain, const char *bold)
{
    return !FT_Init_FreeType(&library) && !FT_New_Face(library, plain, 0, &own[0]) && !FT_New_Face(library, bold, 0, &own[1]);
}

/* A font that has a character which ours hasn't, or NULL. */
static FT_Face other_with(uint32_t c)
{
    for (int i = 0; i < others; i++)
        if (FT_Get_Char_Index(other[i], c))
            return other[i];
    if (others == (int)(sizeof other / sizeof *other))
        return NULL;
    FcPattern *p = FcPatternCreate();
    FcCharSet *set = FcCharSetCreate();
    FT_Face got = NULL;
    FcResult r;
    FcCharSetAddChar(set, c);
    FcPatternAddCharSet(p, FC_CHARSET, set);
    FcPatternAddString(p, FC_FAMILY, (const FcChar8 *)"monospace");
    FcPatternAddInteger(p, FC_SPACING, FC_MONO);
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    /* The nearest may not have it, so go on until one does. */
    FcFontSet *all = FcFontSort(NULL, p, FcTrue, NULL, &r);
    for (int i = 0; all && i < all->nfont && !got; i++) {
        FcCharSet *has;
        FcChar8 *file;
        int index = 0;
        if (FcPatternGetCharSet(all->fonts[i], FC_CHARSET, 0, &has) != FcResultMatch || !FcCharSetHasChar(has, c)
            || FcPatternGetString(all->fonts[i], FC_FILE, 0, &file) != FcResultMatch)
            continue;
        FcPatternGetInteger(all->fonts[i], FC_INDEX, 0, &index);
        FT_Face f;
        if (FT_New_Face(library, (const char *)file, index, &f))
            continue;
        if (FT_Get_Char_Index(f, c))
            got = other[others++] = f;
        else
            FT_Done_Face(f);
    }
    if (all)
        FcFontSetDestroy(all);
    FcCharSetDestroy(set);
    FcPatternDestroy(p);
    return got;
}

/* Put a character's shape on a plate that is `margin` larger than its cells all round. */
static void ink_character(struct plate *p, uint32_t c, int look, int places, int margin)
{
    FT_Face f = own[look & STRONG];
    int room = places * cell_wide;
    bool ours = FT_Get_Char_Index(f, c) != 0;
    int load = FT_LOAD_NO_HINTING;

    if (!ours && !(f = other_with(c))) {                /* nothing has it: a frame in its place */
        struct plate in = {p->at + margin * p->stride + margin, room, cell_high, p->stride};
        int t = cell_wide / 10 + 1, x1 = room - t, y0 = cell_high / 5, y1 = cell_high * 4 / 5;
        fill(&in, t, y0, x1, y0 + t, 255);
        fill(&in, t, y1 - t, x1, y1, 255);
        fill(&in, t, y0, 2 * t, y1, 255);
        fill(&in, x1 - t, y0, x1, y1, 255);
        return;
    }
    if (FT_IS_SCALABLE(f))
        FT_Set_Pixel_Sizes(f, 0, (unsigned)dots);
    else if (f->num_fixed_sizes)                        /* pictures, in one size only */
        FT_Select_Size(f, 0);
    if (!ours)
        load |= FT_LOAD_COLOR;
    if (FT_Load_Char(f, c, load))
        return;
    /* Ours is narrow. Another font's letter that is too wide is pressed together to match,
       and made a little heavier, since that takes from its strokes. */
    FT_GlyphSlot g = f->glyph;
    long step = (g->advance.x + 32) >> 6;
    if (!ours && step > room && g->format == FT_GLYPH_FORMAT_OUTLINE) {
        FT_Matrix m = {room * 0x10000 / step, 0, 0, 0x10000};
        FT_Outline_Transform(&g->outline, &m);
        FT_Outline_Embolden(&g->outline, dots * 64 / 28);
        step = room;
    }
    if (look & SLOPING && g->format == FT_GLYPH_FORMAT_OUTLINE) {
        FT_Matrix m = {0x10000, 0x3000, 0, 0x10000};
        FT_Outline_Transform(&g->outline, &m);
        FT_Outline_Translate(&g->outline, -(dots * 64 / 14), 0);
    }
    if (g->format != FT_GLYPH_FORMAT_BITMAP && FT_Render_Glyph(g, FT_RENDER_MODE_NORMAL))
        return;
    FT_Bitmap *b = &g->bitmap;
    if (b->pixel_mode == FT_PIXEL_MODE_BGRA) {          /* a coloured picture: only how bright it is */
        double by = fmin((double)room / b->width, (double)dots / b->rows);
        int w = (int)(b->width * by), h = (int)(b->rows * by), x0 = margin + (room - w) / 2, y0 = margin + (cell_high - h) / 2;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int ax = (int)(x / by), ay = (int)(y / by), bx = (int)((x + 1) / by), cy = (int)((y + 1) / by);
                long sum = 0, n = 0;
                for (int v = ay; v < cy && v < (int)b->rows; v++)
                    for (int u = ax; u < bx && u < (int)b->width; u++, n++) {
                        const uint8_t *q = b->buffer + v * b->pitch + u * 4;
                        sum += (q[0] * 20 + q[1] * 50 + q[2] * 30) / 100;
                    }
                if (n && x0 + x >= 0 && x0 + x < p->wide && y0 + y >= 0 && y0 + y < p->high)
                    p->at[(y0 + y) * p->stride + x0 + x] = (uint8_t)(sum / n);
            }
        return;
    }
    int x0 = margin + g->bitmap_left + (ours ? 0 : (int)(room - step) / 2);
    int y0 = margin + (cell_high - dots * 11 / 10) / 2 + dots * 7 / 8 - g->bitmap_top;
    for (int y = 0; y < (int)b->rows; y++)
        for (int x = 0; x < (int)b->width; x++) {
            uint8_t v = b->pixel_mode == FT_PIXEL_MODE_MONO ? (b->buffer[y * b->pitch + x / 8] >> (7 - x % 8) & 1) * 255
                                                            : b->buffer[y * b->pitch + x];
            if (x0 + x >= 0 && x0 + x < p->wide && y0 + y >= 0 && y0 + y < p->high && v > p->at[(y0 + y) * p->stride + x0 + x])
                p->at[(y0 + y) * p->stride + x0 + x] = v;
        }
}

static void forget_drawn(void)
{
    for (int i = 0; i < MOST_DRAWN; i++) {
        free(drawn[i].ink);
        free(drawn[i].glow);
        drawn[i] = (struct drawn){0};
    }
    drawn_now = 0;
}

/* Characters with marks on them, which come with a number past the last that there is. */
static struct { uint32_t c[8]; int n; } *marked;
static long marked_now;

static void marked_as(long c, const char *words)
{
    long i = c - 0x110000;
    if (i < 0 || i > 1000000)
        return;
    if (i >= marked_now) {
        void *more = realloc(marked, (size_t)(i + 64) * sizeof *marked);
        if (!more)
            return;
        marked = more;
        memset(marked + marked_now, 0, (size_t)(i + 64 - marked_now) * sizeof *marked);
        marked_now = i + 64;
    }
    for (int n = marked[i].n = 0; n < 8 && *words; n++) {
        marked[i].c[n] = next_character(&words);
        marked[i].n = n + 1;
    }
}

/* A character as light. Each is only worked out once. NULL if there is nothing to see. */
static struct drawn *draw_character(uint32_t c, int look, int places)
{
    if (c <= 32 || c == 0xa0)
        return NULL;
    if (drawn_now > MOST_DRAWN * 3 / 4)
        forget_drawn();
    uint32_t i = (c * 2654435761u ^ (uint32_t)(look * 77 + places * 1009)) & (MOST_DRAWN - 1);
    for (; drawn[i].ink; i = (i + 1) & (MOST_DRAWN - 1))
        if (drawn[i].c == c && drawn[i].look == look && drawn[i].places == places)
            return &drawn[i];

    /* With room all round for the glow, which is cut to the height of a line at the end. */
    int w = places * cell_wide + 2 * edge, h = cell_high + 2 * edge;
    uint8_t *ink = calloc((size_t)(w * h), 1), *glow = malloc((size_t)(w * h)), *line = malloc((size_t)(w > h ? w : h));
    struct drawn *d = &drawn[i];
    d->ink = malloc((size_t)(w * cell_high));
    d->glow = malloc((size_t)(w * cell_high));
    if (!ink || !glow || !line || !d->ink || !d->glow) {
        l66_refuse("Memory. None left");
        return NULL;
    }
    struct plate whole = {ink, w, h, w}, cell = {ink + edge * w + edge, places * cell_wide, cell_high, w};
    if (c >= 0x110000) {
        for (int n = 0; c - 0x110000 < marked_now && n < marked[c - 0x110000].n; n++)
            ink_character(&whole, marked[c - 0x110000].c[n], look, places, edge);
    } else if (draw_shape(&cell, c)) {
        /* These go on in the next cell, so the light must not end at the edge of this one. */
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int from_x = x < edge ? edge : x >= w - edge ? w - edge - 1 : x, from_y = y < edge ? edge : y >= h - edge ? h - edge - 1 : y;
                ink[y * w + x] = ink[from_y * w + from_x];
            }
    } else {
        ink_character(&whole, c, look, places, edge);
    }
    bool is_shape = c >= 0x2500 && c < 0x25a0;
    light(ink, glow, line, w, h, dots);
    if (is_shape)                       /* and none of what was only made up for that is kept */
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
                if (x < edge || x >= w - edge)
                    ink[y * w + x] = glow[y * w + x] = 0;
    memcpy(d->ink, ink + edge * w, (size_t)(w * cell_high));
    memcpy(d->glow, glow + edge * w, (size_t)(w * cell_high));
    free(ink);
    free(glow);
    free(line);
    d->c = c;
    d->look = (uint8_t)look;
    d->places = (uint8_t)places;
    d->wide = w;
    drawn_now++;
    return d;
}

/* ---- The picture ---- */

static int columns, lines, dots_wide, dots_high, pad_x, pad_y;
static long *shown;                     /* what each cell has in it now       */
static uint32_t *canvas;                /* and how that looks                 */
static bool *changed;                   /* cells that have to be drawn again  */
static bool *line_damaged;              /* and lines that have to be sent     */
static bool all_damaged;
static uint32_t colours[1024];          /* by the numbers that cells have     */

struct sheet {                          /* pixels that the compositor can read */
    struct wl_buffer *buffer;
    uint32_t *pixel;
    size_t size;
    int wide, high, lines;
    bool busy, whole_stale, *stale;     /* lines that are not as the canvas has them */
};
static struct sheet *sheet[3];

static void sheet_end(struct sheet *s)
{
    wl_buffer_destroy(s->buffer);
    munmap(s->pixel, s->size);
    free(s->stale);
    free(s);
}

static void sheet_free(void *data, struct wl_buffer *b)
{
    struct sheet *s = data;
    (void)b;
    s->busy = false;
    for (int i = 0; i < 3; i++)
        if (sheet[i] == s)
            return;
    sheet_end(s);                       /* it was for another size */
}
static const struct wl_buffer_listener sheet_ears = {sheet_free};

/* One that nobody is reading, of the right size, or NULL. */
static struct sheet *sheet_new(void)
{
    for (int i = 0; i < 3; i++) {
        struct sheet *s = sheet[i];
        if (s && (s->wide != dots_wide || s->high != dots_high || s->lines != lines)) {
            sheet[i] = NULL;
            if (!s->busy)
                sheet_end(s);
            s = NULL;
        }
        if (s && !s->busy)
            return s;
        if (s)
            continue;
        s = calloc(1, sizeof *s);
        int fd = memfd_create("mondas", MFD_CLOEXEC);
        if (!s || fd < 0)
            return NULL;
        s->wide = dots_wide;
        s->high = dots_high;
        s->lines = lines;
        s->size = (size_t)dots_wide * (size_t)dots_high * 4;
        s->stale = calloc((size_t)lines, sizeof *s->stale);
        s->whole_stale = true;
        if (!s->stale || ftruncate(fd, (off_t)s->size)
            || (s->pixel = mmap(NULL, s->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED) {
            close(fd);
            free(s->stale);
            free(s);
            return NULL;
        }
        struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int)s->size);
        s->buffer = wl_shm_pool_create_buffer(pool, 0, dots_wide, dots_high, dots_wide * 4, WL_SHM_FORMAT_XRGB8888);
        wl_shm_pool_destroy(pool);
        close(fd);
        wl_buffer_add_listener(s->buffer, &sheet_ears, s);
        return sheet[i] = s;
    }
    return NULL;
}

/* The sizes that follow from the scale and what was asked for. */
static void measure(void)
{
    int was = dots;
    dots = (int)(size_asked * scale + 0.5);
    if (dots < 6)
        dots = 6;
    if (dots != was) {
        FT_Set_Pixel_Sizes(own[0], 0, (unsigned)dots);
        cell_wide = FT_Load_Char(own[0], '0', FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING) ? dots / 2 : (int)((own[0]->glyph->advance.x + 32) >> 6);
        cell_high = dots * 23 / 20;
        edge = 3 * (dots / 12 + 1) + 1;         /* as far as the glow reaches */
        forget_drawn();
    }
    if (!wide || !high)
        return;
    dots_wide = (int)(wide * scale + 0.5);
    dots_high = (int)(high * scale + 0.5);
    pad_x = pad_y = (int)(5 * scale);
    int c = (dots_wide - 2 * pad_x) / cell_wide, l = (dots_high - 2 * pad_y) / cell_high;
    columns = c < 2 ? 2 : c > 1000 ? 1000 : c;
    lines = l < 1 ? 1 : l > 1000 ? 1000 : l;
    size_t cells = (size_t)columns * (size_t)lines;
    free(shown);
    free(canvas);
    free(changed);
    free(line_damaged);
    shown = malloc(cells * sizeof *shown);
    canvas = malloc((size_t)dots_wide * (size_t)dots_high * 4);
    changed = calloc(cells, sizeof *changed);
    line_damaged = calloc((size_t)lines, sizeof *line_damaged);
    if (!shown || !canvas || !changed || !line_damaged) {
        l66_refuse("Memory. None left");
        return;
    }
    for (size_t i = 0; i < cells; i++)
        shown[i] = -1;
    for (size_t i = 0; i < (size_t)dots_wide * (size_t)dots_high; i++)
        canvas[i] = colours[0];
    all_damaged = true;
    for (int i = 0; i < 3; i++)
        if (sheet[i])
            sheet[i]->whole_stale = true;
    tell(l66_NEWS_SIZED);
}

static void set_colour(long n, long rgb)
{
    if (n >= 0 && n < 1024)
        colours[n] = (uint32_t)rgb;
}

/* A cell's number, as apps/cells.l66 has it. 21 bits are the character, 9 the letter's
   colour, 9 the one behind it, and then a bit for each way that it can look. */
enum { IS_BOLD, IS_DIM, IS_SLANTED, IS_UNDERLINED, IS_SWAPPED, IS_STRUCK, IS_UNSEEN, GOES_ON, FIRST_HALF, SECOND_HALF, LEFT_OVER,
       IS_CHOSEN, MARK_BLOCK, MARK_LINE, MARK_BAR, MARK_FRAME, PICTURED };
#define IS(cell, way) ((cell) >> (39 + (way)) & 1)
enum { PLAIN_LETTER = 600, CHOSEN_PAPER, CHOSEN_LETTER, MARK_PAPER, MARK_LETTER, BEHIND_BY_NUMBER = 700 };

static void put_cell(long column, long line, long cell)
{
    if (column < 1 || column > columns || line < 1 || line > lines)
        return;
    size_t i = (size_t)((line - 1) * columns + column - 1);
    if (shown[i] == cell)
        return;
    shown[i] = cell;
    changed[i] = true;
}

static uint32_t mixed(uint32_t a, uint32_t b)           /* half of each */
{
    return ((a & 0xfefefe) >> 1) + ((b & 0xfefefe) >> 1);
}

/* The letter's colour and the one behind it. */
static void colours_of(long cell, uint32_t *letter, uint32_t *paper)
{
    long l = cell >> 21 & 511, p = cell >> 30 & 511;
    *letter = colours[l ? l : PLAIN_LETTER];
    *paper = colours[p && p <= 16 ? BEHIND_BY_NUMBER + p : p];
    if (IS(cell, IS_DIM))
        *letter = mixed(*letter, *paper);
    if (IS(cell, IS_SWAPPED)) {
        uint32_t t = *letter;
        *letter = *paper;
        *paper = t;
    }
    if (IS(cell, IS_CHOSEN)) {
        *letter = colours[CHOSEN_LETTER];
        *paper = colours[CHOSEN_PAPER];
    }
    if (IS(cell, MARK_BLOCK)) {
        *letter = colours[MARK_LETTER];
        *paper = colours[MARK_PAPER];
    }
    if (IS(cell, IS_UNSEEN))
        *letter = *paper;
}

/* Two or three marks that are drawn as one have numbers of their own: see fonts/make.py. */
static int places_of(long cell)
{
    long c = cell & 0x1fffff;
    return !IS(cell, FIRST_HALF) ? 1 : c >= 0xf8e8 && c <= 0xf8ff ? 3 : 2;
}

/* Draw the pictures that are in part of a line. BEHIND says which: those that are behind
   the letters, or the others. */
static void draw_pictures(int line, int from, int to, bool behind, uint32_t *dot, int stride)
{
    int top = line * cell_high, left = from * cell_wide, right = to * cell_wide;
    const long *row = shown + line * columns;
    for (int i = 0; i < showing_now; i++) {
        const struct shown *s = &showing[i];
        if ((s->way == 0) != behind || s->x >= right || s->x + s->w <= left || s->y >= top + cell_high || s->y + s->h <= top)
            continue;
        if (top < show_from || top >= show_to)
            continue;
        const uint32_t *is = sized_for(s);
        if (!is)
            continue;
        int x0 = s->x > left ? s->x : left, x1 = s->x + s->w < right ? s->x + s->w : right;
        int y0 = s->y > top ? s->y : top, y1 = s->y + s->h < top + cell_high ? s->y + s->h : top + cell_high;
        for (int x = x0; x < x1;) {
            int c = x / cell_wide, end = (c + 1) * cell_wide < x1 ? (c + 1) * cell_wide : x1;
            long cell = row[c];
            /* Behind letters it shows where nothing else has been given a colour. */
            bool here = s->way == 2 ? IS(cell, PICTURED) : s->way == 1 || (!(cell >> 30 & 511) && !IS(cell, IS_SWAPPED) && !IS(cell, IS_CHOSEN) && !IS(cell, MARK_BLOCK));
            for (int y = y0; here && y < y1; y++)
                for (int k = x; k < end; k++) {
                    uint32_t *d = dot + (size_t)(y - top) * (size_t)stride + (k - left);
                    *d = picture_over(is[(size_t)(y - s->y) * (size_t)s->w + (size_t)(k - s->x)], *d, colours + 17);
                }
            x = end;
        }
    }
}

/* Pictures that are not where they were a moment ago, or not the same: draw the cells
   again that they are in, and that they were in. */
static void pictures_moved(void)
{
    for (int way = 0; way < 2; way++) {
        const struct shown *a = way ? showed : showing, *b = way ? showing : showed;
        int n = way ? showed_now : showing_now, m = way ? showing_now : showed_now;
        for (int i = 0; i < n; i++) {
            bool same = false;
            for (int j = 0; j < m && !same; j++)
                same = !memcmp(&a[i], &b[j], sizeof *a);
            if (same)
                continue;
            for (int l = a[i].y < 0 ? 0 : a[i].y / cell_high; l < lines && l * cell_high < a[i].y + a[i].h; l++)
                for (int c = a[i].x < 0 ? 0 : a[i].x / cell_wide; c < columns && c * cell_wide < a[i].x + a[i].w; c++)
                    changed[l * columns + c] = true;
        }
    }
    memcpy(showed, showing, sizeof showing);
    showed_now = showing_now;
    sizes_over();
}

static void colours_true(bool on)
{
    true_colours = on;
    showed_now = 0;                     /* so that they are all drawn again */
    for (int i = 0; shown && i < columns * lines; i++)
        changed[i] = true;
}

/* Draw part of a line again. Letters shine a little way into the cells beside them, so
   those are looked at too. */
static void draw_part(int line, int from, int to)
{
    static uint8_t *ink, *glow;
    static uint32_t *ground;            /* what is behind the letters, if that is a picture */
    static size_t room;
    const long *row = shown + line * columns;
    int across = (to - from) * cell_wide, stride = across;
    size_t size = (size_t)(stride * cell_high);

    if (size > room) {
        free(ink);
        free(glow);
        free(ground);
        ink = malloc(size);
        glow = malloc(size);
        ground = malloc(size * 4);
        room = size;
        if (!ink || !glow || !ground) {
            l66_refuse("Memory. None left");
            return;
        }
    }
    memset(ink, 0, size);
    memset(glow, 0, size);
    for (int c = from > 2 ? from - 3 : 0; c < to + 2 && c < columns; c++) {
        long cell = row[c];
        if (cell < 0 || IS(cell, SECOND_HALF) || IS(cell, IS_UNSEEN))
            continue;
        int places = places_of(cell), x = (c - from) * cell_wide;
        struct drawn *d = draw_character((uint32_t)(cell & 0x1fffff), (IS(cell, IS_BOLD) ? STRONG : 0) | (IS(cell, IS_SLANTED) ? SLOPING : 0), places);
        if (d) {
            int x0 = x - edge, skip = x0 < 0 ? -x0 : 0, end = x0 + d->wide > across ? across - x0 : d->wide;
            for (int y = 0; y < cell_high; y++) {
                uint8_t *i = ink + y * stride + x0, *g = glow + y * stride + x0;
                const uint8_t *di = d->ink + y * d->wide, *dg = d->glow + y * d->wide;
                for (int k = skip; k < end; k++) {
                    int a = i[k] + di[k], b = g[k] + dg[k];
                    i[k] = (uint8_t)(a > 255 ? 255 : a);
                    g[k] = (uint8_t)(b > 255 ? 255 : b);
                }
            }
        }
        /* Lines under and through it, and the marks for typing that are only lines. */
        struct plate p = {ink, across, cell_high, stride};
        int t = cell_wide > 11 ? cell_wide / 6 : 1, x1 = x + places * cell_wide;
        if (IS(cell, IS_UNDERLINED))
            fill(&p, x, cell_high - 2 * t, x1, cell_high - t, 255);
        if (IS(cell, IS_STRUCK))
            fill(&p, x, cell_high / 2, x1, cell_high / 2 + t, 255);
        if (IS(cell, MARK_LINE))
            fill(&p, x, cell_high - 2 * t, x1, cell_high, 255);
        if (IS(cell, MARK_BAR))
            fill(&p, x, 0, x + 2 * t, cell_high, 255);
        if (IS(cell, MARK_FRAME)) {
            fill(&p, x, 0, x1, t, 255);
            fill(&p, x, cell_high - t, x1, cell_high, 255);
            fill(&p, x, 0, x + t, cell_high, 255);
            fill(&p, x1 - t, 0, x1, cell_high, 255);
        }
    }
    bool backed = false;
    for (int i = 0; i < showing_now; i++)
        backed |= showing[i].way == 0;
    if (backed) {
        for (int c = from; c < to; c++) {
            uint32_t letter, paper;
            colours_of(row[c], &letter, &paper);
            for (int y = 0; y < cell_high; y++)
                for (int x = 0; x < cell_wide; x++)
                    ground[y * stride + (c - from) * cell_wide + x] = paper;
        }
        draw_pictures(line, from, to, true, ground, stride);
    }
    for (int c = from; c < to; c++) {
        uint32_t letter, paper;
        colours_of(row[c], &letter, &paper);
        int lr = letter >> 16 & 255, lg = letter >> 8 & 255, lb = letter & 255;
        int pr = paper >> 16 & 255, pg = paper >> 8 & 255, pb = paper & 255;
        for (int y = 0; y < cell_high; y++) {
            uint32_t *to_dot = canvas + (size_t)(pad_y + line * cell_high + y) * (size_t)dots_wide + pad_x + c * cell_wide;
            const uint8_t *i = ink + y * stride + (c - from) * cell_wide, *g = glow + y * stride + (c - from) * cell_wide;
            for (int x = 0; x < cell_wide; x++) {
                int a = i[x], b = g[x];
                if (backed) {
                    paper = ground[y * stride + (c - from) * cell_wide + x];
                    pr = paper >> 16 & 255, pg = paper >> 8 & 255, pb = paper & 255;
                }
                if (!(a | b)) {
                    to_dot[x] = paper;
                    continue;
                }
                b = bloom(a, b, lg);
                int rest = 255 - a - b;
                rest = rest < 0 ? 0 : rest;
                int R = (lr * a + GLASS_RED * b + pr * rest) / 255, G = (lg * a + GLASS_GREEN * b + pg * rest) / 255,
                    B = (lb * a + GLASS_BLUE * b + pb * rest) / 255;
                to_dot[x] = (uint32_t)((R > 255 ? 255 : R) << 16 | (G > 255 ? 255 : G) << 8 | (B > 255 ? 255 : B));
            }
        }
    }
    if (showing_now)
        draw_pictures(line, from, to, false, canvas + (size_t)(pad_y + line * cell_high) * (size_t)dots_wide + pad_x + from * cell_wide, dots_wide);
    line_damaged[line] = true;
}

static void frame_over(void *data, struct wl_callback *c, uint32_t time)
{
    (void)data;
    (void)time;
    wl_callback_destroy(c);
    waits_for_frame = false;
}
static const struct wl_callback_listener frame_ears = {frame_over};

/* Everything has been put. Draw what differs, and show it. */
static void show_picture(void)
{
    struct sheet *s = configured && canvas ? sheet_new() : NULL;
    if (!s)
        return;                         /* still wanted, so it is asked for again */
    wants_drawing = false;
    pictures_moved();
    bool any = all_damaged;
    for (int l = 0; l < lines; l++)
        for (int c = 0; c < columns; c++)
            if (changed[l * columns + c]) {
                int from = c > 0 ? c - 1 : 0, to = c + 1;
                for (int n = 0; to < columns && n < 4; to++, n++)       /* near ones together */
                    if (changed[l * columns + to])
                        n = -1;
                for (int i = c; i < to; i++)
                    changed[l * columns + i] = false;
                /* never half of a character */
                while (from > 0 && IS(shown[l * columns + from], SECOND_HALF))
                    from--;
                draw_part(l, from, to);
                any = true;
                c = to - 1;
            }
    if (!any)
        return;
    for (int l = 0; l < lines; l++)
        if (line_damaged[l])
            for (int i = 0; i < 3; i++)
                if (sheet[i])
                    sheet[i]->stale[l] = true;
    size_t one = (size_t)cell_high * (size_t)dots_wide;
    if (s->whole_stale)
        memcpy(s->pixel, canvas, s->size);
    else
        for (int l = 0; l < lines; l++)
            if (s->stale[l]) {
                size_t at = (size_t)(pad_y + l * cell_high) * (size_t)dots_wide;
                memcpy(s->pixel + at, canvas + at, one * 4);
            }
    s->whole_stale = false;
    memset(s->stale, 0, (size_t)lines * sizeof *s->stale);
    s->busy = true;
    wl_surface_attach(surface, s->buffer, 0, 0);
    if (all_damaged)
        wl_surface_damage_buffer(surface, 0, 0, dots_wide, dots_high);
    else
        for (int l = 0; l < lines; l++)
            if (line_damaged[l])
                wl_surface_damage_buffer(surface, 0, pad_y + l * cell_high, dots_wide, cell_high);
    if (viewport)
        wp_viewport_set_destination(viewport, wide, high);
    struct wl_region *solid = wl_compositor_create_region(compositor);
    wl_region_add(solid, 0, 0, wide, high);
    wl_surface_set_opaque_region(surface, solid);
    wl_region_destroy(solid);
    wl_callback_add_listener(wl_surface_frame(surface), &frame_ears, NULL);
    waits_for_frame = true;
    wl_surface_commit(surface);
    all_damaged = false;
    memset(line_damaged, 0, (size_t)lines * sizeof *line_damaged);
}

static void want_drawing(void)
{
    if (!wants_drawing)
        wanted_since = milliseconds();
    wants_drawing = true;
}

static void letter_size(long n)
{
    size_asked = (int)n;
    measure();
}

/* ---- The window ---- */

static void still_there(void *data, struct xdg_wm_base *b, uint32_t n)
{
    (void)data;
    xdg_wm_base_pong(b, n);
}
static const struct xdg_wm_base_listener shell_ears = {still_there};

static int wide_asked, high_asked;
static void role_set(void *data, struct xdg_surface *r, uint32_t n)
{
    (void)data;
    xdg_surface_ack_configure(r, n);
    int w = wide_asked ? wide_asked : wide ? wide : 960, h = high_asked ? high_asked : high ? high : 600;
    bool same = configured && w == wide && h == high;
    configured = true;
    wide = w;
    high = h;
    if (same)
        wl_surface_commit(surface);
    else
        measure();
}
static const struct xdg_surface_listener role_ears = {role_set};

static void window_set(void *data, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *states)
{
    (void)data, (void)t, (void)states;
    wide_asked = w;
    high_asked = h;
}
static void window_closed(void *data, struct xdg_toplevel *t)
{
    (void)data, (void)t;
    tell(l66_NEWS_CLOSE_ASKED);
}
static void window_bounds(void *data, struct xdg_toplevel *t, int32_t w, int32_t h) { (void)data, (void)t, (void)w, (void)h; }
static void window_can(void *data, struct xdg_toplevel *t, struct wl_array *a) { (void)data, (void)t, (void)a; }
static const struct xdg_toplevel_listener window_ears = {window_set, window_closed, window_bounds, window_can};

static void scale_set(void *data, struct wp_fractional_scale_v1 *f, uint32_t n)
{
    (void)data, (void)f;
    if (n / 120.0 == scale)
        return;
    scale = n / 120.0;
    if (configured)
        measure();
}
static const struct wp_fractional_scale_v1_listener scale_ears = {scale_set};

/* ---- Keys ---- */

static struct xkb_context *keys_context;
static struct xkb_keymap *keymap;
static struct xkb_state *keys;
static struct xkb_compose_state *composing;
static int repeat_each = 40, repeat_after = 600;
static struct { uint32_t key; long at; } again;         /* the one that is held down */

static void key_says(uint32_t key, bool is_again)
{
    uint32_t code = key + 8;
    const xkb_keysym_t *syms;
    if (!keys)
        return;
    struct news *n = tell(l66_NEWS_KEY);
    xkb_keysym_t sym = xkb_state_key_get_one_sym(keys, code);
    /* By the first layout, so that Ctrl C is on the same key in every language. */
    if (xkb_keymap_key_get_syms_by_level(keymap, code, 0, 0, &syms) > 0)
        xkb_keysym_get_name(syms[0], n->name, sizeof n->name);
    static const char *held[] = {XKB_MOD_NAME_SHIFT, XKB_MOD_NAME_ALT, XKB_MOD_NAME_CTRL, XKB_MOD_NAME_LOGO};
    for (int i = 0; i < 4; i++)
        if (xkb_state_mod_name_is_active(keys, held[i], XKB_STATE_MODS_EFFECTIVE) > 0)
            n->held |= 1L << i;
    if (composing && !is_again && xkb_compose_state_feed(composing, sym) == XKB_COMPOSE_FEED_ACCEPTED)
        switch (xkb_compose_state_get_status(composing)) {      /* ' and then e, say */
        case XKB_COMPOSE_COMPOSING:
        case XKB_COMPOSE_CANCELLED:
            strcpy(n->name, "");
            return;
        case XKB_COMPOSE_COMPOSED:
            strcpy(n->name, "");
            xkb_compose_state_get_utf8(composing, n->typed, sizeof n->typed);
            xkb_compose_state_reset(composing);
            return;
        case XKB_COMPOSE_NOTHING:
            break;
        }
    if (xkb_keysym_to_utf8(sym, n->typed, sizeof n->typed) <= 0 || (unsigned char)*n->typed < 32 || *n->typed == 127)
        *n->typed = 0;
}

static void keyboard_map(void *data, struct wl_keyboard *k, uint32_t format, int fd, uint32_t size)
{
    (void)data, (void)k;
    char *words = format == WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1 ? mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    close(fd);
    if (words == MAP_FAILED)
        return;
    struct xkb_keymap *m = xkb_keymap_new_from_string(keys_context, words, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(words, size);
    if (!m)
        return;
    xkb_state_unref(keys);
    xkb_keymap_unref(keymap);
    keymap = m;
    keys = xkb_state_new(m);
}
static void keyboard_enter(void *data, struct wl_keyboard *k, uint32_t n, struct wl_surface *s, struct wl_array *down)
{
    (void)data, (void)k, (void)s, (void)down;
    serial = n;
    tell(l66_NEWS_FOCUSED);
}
static void keyboard_leave(void *data, struct wl_keyboard *k, uint32_t n, struct wl_surface *s)
{
    (void)data, (void)k, (void)n, (void)s;
    again.at = 0;
    tell(l66_NEWS_UNFOCUSED);
}
static void keyboard_key(void *data, struct wl_keyboard *k, uint32_t n, uint32_t time, uint32_t key, uint32_t state)
{
    (void)data, (void)k, (void)time;
    serial = n;
    if (state != WL_KEYBOARD_KEY_STATE_PRESSED) {
        if (again.key == key)
            again.at = 0;
        return;
    }
    key_says(key, false);
    if (keymap && repeat_each > 0 && xkb_keymap_key_repeats(keymap, key + 8)) {
        again.key = key;
        again.at = milliseconds() + repeat_after;
    }
}
static void keyboard_held(void *data, struct wl_keyboard *k, uint32_t n, uint32_t down, uint32_t latched, uint32_t locked, uint32_t group)
{
    (void)data, (void)k, (void)n;
    if (keys)
        xkb_state_update_mask(keys, down, latched, locked, 0, 0, group);
}
static void keyboard_repeats(void *data, struct wl_keyboard *k, int32_t rate, int32_t delay)
{
    (void)data, (void)k;
    repeat_each = rate > 0 ? 1000 / rate : 0;
    repeat_after = delay;
}
static const struct wl_keyboard_listener keyboard_ears = {
    keyboard_map, keyboard_enter, keyboard_leave, keyboard_key, keyboard_held, keyboard_repeats};

/* ---- The pointer ---- */

static double at_x, at_y, turned;
static long at_column, at_line;
static int wheel_clicks;

static struct news *tell_pointer(int what, long button)
{
    struct news *n = tell(what);
    double x = at_x * scale - pad_x, y = at_y * scale - pad_y;
    long c = x < 0 ? 1 : (long)(x / cell_wide) + 1, l = y < 0 ? 1 : (long)(y / cell_high) + 1;
    n->column = at_column = c > columns ? columns : c;
    n->line = at_line = l > lines ? lines : l;
    n->button = button;
    /* Above the first line or below the last: a selection goes on from there. */
    n->number = y < 0 ? -1 : y > lines * cell_high ? 1 : 0;
    if (keys)
        n->held = (xkb_state_mod_name_is_active(keys, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0)
                | (xkb_state_mod_name_is_active(keys, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0) << 1
                | (xkb_state_mod_name_is_active(keys, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0) << 2;
    return n;
}
static void pointer_enter(void *data, struct wl_pointer *p, uint32_t n, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y)
{
    (void)data, (void)p, (void)s;
    at_x = wl_fixed_to_double(x);
    at_y = wl_fixed_to_double(y);
    if (shape)
        wp_cursor_shape_device_v1_set_shape(shape, n, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT);
}
static void pointer_leave(void *data, struct wl_pointer *p, uint32_t n, struct wl_surface *s) { (void)data, (void)p, (void)n, (void)s; }
static void pointer_motion(void *data, struct wl_pointer *p, uint32_t time, wl_fixed_t x, wl_fixed_t y)
{
    (void)data, (void)p, (void)time;
    at_x = wl_fixed_to_double(x);
    at_y = wl_fixed_to_double(y);
    /* Only when it comes to another cell. It moves a thousand times a second. */
    double px = at_x * scale - pad_x, py = at_y * scale - pad_y;
    static bool was_outside;
    bool outside = py < 0 || py > lines * cell_high;
    if (cell_wide && ((long)(px / cell_wide) + 1 != at_column || (long)(py / cell_high) + 1 != at_line || outside != was_outside))
        tell_pointer(l66_NEWS_POINTER_MOVED, 0);
    was_outside = outside;
}
static void pointer_button(void *data, struct wl_pointer *p, uint32_t n, uint32_t time, uint32_t button, uint32_t state)
{
    (void)data, (void)p, (void)time;
    long b = button == BTN_LEFT ? 1 : button == BTN_MIDDLE ? 2 : button == BTN_RIGHT ? 3 : 0;
    serial = n;
    if (b)
        tell_pointer(state == WL_POINTER_BUTTON_STATE_PRESSED ? l66_NEWS_PRESSED : l66_NEWS_RELEASED, b);
}
static void pointer_axis(void *data, struct wl_pointer *p, uint32_t time, uint32_t axis, wl_fixed_t by)
{
    (void)data, (void)p, (void)time;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL)
        turned += wl_fixed_to_double(by);
}
/* A wheel goes three lines for each click. Fingers go as far as they move. */
static void pointer_frame(void *data, struct wl_pointer *p)
{
    (void)data, (void)p;
    static double left_over;
    if (!cell_high)
        return;
    left_over += wheel_clicks ? wheel_clicks * 3 : turned * scale / cell_high;
    turned = wheel_clicks = 0;
    long n = (long)left_over;
    left_over -= (double)n;
    if (n)
        tell_pointer(l66_NEWS_WHEEL, 0)->number = n;
}
static void pointer_source(void *data, struct wl_pointer *p, uint32_t s) { (void)data, (void)p, (void)s; }
static void pointer_stop(void *data, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)data, (void)p, (void)t, (void)a; }
static void pointer_discrete(void *data, struct wl_pointer *p, uint32_t axis, int32_t n)
{
    (void)data, (void)p;
    if (axis == WL_POINTER_AXIS_VERTICAL_SCROLL)
        wheel_clicks += n;
}
static const struct wl_pointer_listener pointer_ears = {
    .enter = pointer_enter, .leave = pointer_leave, .motion = pointer_motion, .button = pointer_button, .axis = pointer_axis,
    .frame = pointer_frame, .axis_source = pointer_source, .axis_stop = pointer_stop, .axis_discrete = pointer_discrete};

static void seat_has(void *data, struct wl_seat *s, uint32_t can)
{
    (void)data;
    if (can & WL_SEAT_CAPABILITY_KEYBOARD && !keyboard) {
        keyboard = wl_seat_get_keyboard(s);
        wl_keyboard_add_listener(keyboard, &keyboard_ears, NULL);
    }
    if (can & WL_SEAT_CAPABILITY_POINTER && !pointer) {
        pointer = wl_seat_get_pointer(s);
        wl_pointer_add_listener(pointer, &pointer_ears, NULL);
        if (shapes)
            shape = wp_cursor_shape_manager_v1_get_pointer(shapes, pointer);
    }
}
static void seat_name(void *data, struct wl_seat *s, const char *name) { (void)data, (void)s, (void)name; }
static const struct wl_seat_listener seat_ears = {seat_has, seat_name};

/* ---- Copying and pasting ----

   What is copied stays here until another program asks for it, and then goes to it through
   a pipe. Pasting is the same the other way round. Neither may keep us waiting, since the
   program at the other end could be slow, or could be this one. */

struct pipe {
    struct pipe *after;
    int fd;
    bool out;
    char *data;
    size_t length, done;
};
static struct pipe *pipes;

static void pipe_new(int fd, bool out, const char *data, size_t length)
{
    struct pipe *p = calloc(1, sizeof *p);
    if (!p || (out && !(p->data = malloc(length + 1)))) {
        free(p);
        close(fd);
        return;
    }
    if (out)
        memcpy(p->data, data, length);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    p->fd = fd;
    p->out = out;
    p->length = length;
    p->after = pipes;
    pipes = p;
}

/* Give whether it is finished with. */
static bool pipe_go(struct pipe *p)
{
    if (p->out) {
        ssize_t n = write(p->fd, p->data + p->done, p->length - p->done);
        if (n > 0)
            p->done += (size_t)n;
        return p->done == p->length || (n < 0 && errno != EAGAIN);
    }
    if (p->length + 65536 > p->done) {
        char *more = p->done > 64 << 20 ? NULL : realloc(p->data, p->done * 2 + 131072);        /* 64 MB is enough */
        if (!more)
            return true;
        p->data = more;
        p->length = p->done * 2 + 131072;
    }
    ssize_t n = read(p->fd, p->data + p->done, 65536);
    if (n > 0) {
        p->done += (size_t)n;
        return false;
    }
    if (n < 0 && errno == EAGAIN)
        return false;
    struct news *t = tell(l66_NEWS_PASTED);
    t->data = p->data;
    t->length = (long)p->done;
    p->data = NULL;
    return true;
}

static const char *const sorts[] = {"text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "TEXT", "STRING"};

static void copy_send(void *data, struct wl_data_source *s, const char *sort, int fd)
{
    (void)s, (void)sort;
    pipe_new(fd, true, data, strlen(data));
}
static void copy_over(void *data, struct wl_data_source *s) { free(data); wl_data_source_destroy(s); }
static void copy_target(void *data, struct wl_data_source *s, const char *t) { (void)data, (void)s, (void)t; }
static void copy_nothing(void *data, struct wl_data_source *s) { (void)data, (void)s; }
static void copy_action(void *data, struct wl_data_source *s, uint32_t a) { (void)data, (void)s, (void)a; }
static const struct wl_data_source_listener copy_ears = {copy_target, copy_send, copy_over, copy_nothing, copy_nothing, copy_action};

static void chosen_send(void *data, struct zwp_primary_selection_source_v1 *s, const char *sort, int fd)
{
    (void)s, (void)sort;
    pipe_new(fd, true, data, strlen(data));
}
static void chosen_over(void *data, struct zwp_primary_selection_source_v1 *s) { free(data); zwp_primary_selection_source_v1_destroy(s); }
static const struct zwp_primary_selection_source_v1_listener chosen_ears = {chosen_send, chosen_over};

/* Offer some text to others: on the clipboard, or as what is selected here. */
static void copy_text(const char *words, bool selected)
{
    char *mine = strdup(words);
    if (!mine)
        return;
    if (selected && primaries && primary) {
        struct zwp_primary_selection_source_v1 *s = zwp_primary_selection_device_manager_v1_create_source(primaries);
        zwp_primary_selection_source_v1_add_listener(s, &chosen_ears, mine);
        for (size_t i = 0; i < sizeof sorts / sizeof *sorts; i++)
            zwp_primary_selection_source_v1_offer(s, sorts[i]);
        zwp_primary_selection_device_v1_set_selection(primary, s, serial);
    } else if (!selected && copies && copier) {
        struct wl_data_source *s = wl_data_device_manager_create_data_source(copies);
        wl_data_source_add_listener(s, &copy_ears, mine);
        for (size_t i = 0; i < sizeof sorts / sizeof *sorts; i++)
            wl_data_source_offer(s, sorts[i]);
        wl_data_device_set_selection(copier, s, serial);
    } else {
        free(mine);
    }
}

/* What others offer. The best sort of text that it has is remembered with it, from 1. */
static struct wl_data_offer *offered;
static struct zwp_primary_selection_offer_v1 *chosen;
static int sort_rank(const char *sort)
{
    for (int i = 0; i < (int)(sizeof sorts / sizeof *sorts); i++)
        if (!strcmp(sort, sorts[i]))
            return i + 1;
    return 0;
}
static void offer_sort(void *data, struct wl_data_offer *o, const char *sort)
{
    long was = (long)wl_data_offer_get_user_data(o), n = sort_rank(sort);
    (void)data;
    if (n && (!was || n < was))
        wl_data_offer_set_user_data(o, (void *)n);
}
static void offer_actions(void *data, struct wl_data_offer *o, uint32_t a) { (void)data, (void)o, (void)a; }
static const struct wl_data_offer_listener offer_ears = {offer_sort, offer_actions, offer_actions};
static void copier_offer(void *data, struct wl_data_device *d, struct wl_data_offer *o)
{
    (void)data, (void)d;
    wl_data_offer_add_listener(o, &offer_ears, NULL);
}
static struct wl_data_offer *carried;
static void copier_enter(void *data, struct wl_data_device *d, uint32_t n, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o)
{
    (void)data, (void)d, (void)s, (void)x, (void)y;
    carried = o;                        /* something is being dragged over the window */
    long sort = o ? (long)wl_data_offer_get_user_data(o) : 0;
    if (!o)
        return;
    wl_data_offer_accept(o, n, sort ? sorts[sort - 1] : NULL);
    if (wl_data_offer_get_version(o) >= 3)
        wl_data_offer_set_actions(o, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY, WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY);
}
static void copier_leave(void *data, struct wl_data_device *d)
{
    (void)data, (void)d;
    if (carried)
        wl_data_offer_destroy(carried);
    carried = NULL;
}
static void copier_motion(void *data, struct wl_data_device *d, uint32_t t, wl_fixed_t x, wl_fixed_t y) { (void)data, (void)d, (void)t, (void)x, (void)y; }
static void receive(struct wl_data_offer *o)
{
    long sort = o ? (long)wl_data_offer_get_user_data(o) : 0;
    int end[2];
    if (!sort || pipe2(end, O_CLOEXEC))
        return;
    wl_data_offer_receive(o, sorts[sort - 1], end[1]);
    wl_display_flush(display);
    close(end[1]);
    pipe_new(end[0], false, NULL, 0);
}
static void copier_drop(void *data, struct wl_data_device *d)
{
    (void)data, (void)d;
    receive(carried);
    if (carried && wl_data_offer_get_user_data(carried) && wl_data_offer_get_version(carried) >= 3)
        wl_data_offer_finish(carried);
}
static void copier_selection(void *data, struct wl_data_device *d, struct wl_data_offer *o)
{
    (void)data, (void)d;
    if (offered)
        wl_data_offer_destroy(offered);
    offered = o;
}
static const struct wl_data_device_listener copier_ears = {copier_offer, copier_enter, copier_leave, copier_motion, copier_drop, copier_selection};

static void chosen_sort(void *data, struct zwp_primary_selection_offer_v1 *o, const char *sort)
{
    long was = (long)zwp_primary_selection_offer_v1_get_user_data(o), n = sort_rank(sort);
    (void)data;
    if (n && (!was || n < was))
        zwp_primary_selection_offer_v1_set_user_data(o, (void *)n);
}
static const struct zwp_primary_selection_offer_v1_listener chosen_offer_ears = {chosen_sort};
static void primary_offer(void *data, struct zwp_primary_selection_device_v1 *d, struct zwp_primary_selection_offer_v1 *o)
{
    (void)data, (void)d;
    zwp_primary_selection_offer_v1_add_listener(o, &chosen_offer_ears, NULL);
}
static void primary_selection(void *data, struct zwp_primary_selection_device_v1 *d, struct zwp_primary_selection_offer_v1 *o)
{
    (void)data, (void)d;
    if (chosen)
        zwp_primary_selection_offer_v1_destroy(chosen);
    chosen = o;
}
static const struct zwp_primary_selection_device_v1_listener primary_ears = {primary_offer, primary_selection};

/* Ask for what is on the clipboard, or what is selected somewhere. PASTED brings it. */
static void ask_to_paste(bool selected)
{
    if (!selected) {
        receive(offered);
        return;
    }
    long sort = chosen ? (long)zwp_primary_selection_offer_v1_get_user_data(chosen) : 0;
    int end[2];
    if (!sort || pipe2(end, O_CLOEXEC))
        return;
    zwp_primary_selection_offer_v1_receive(chosen, sorts[sort - 1], end[1]);
    wl_display_flush(display);
    close(end[1]);
    pipe_new(end[0], false, NULL, 0);
}

/* ---- The programs inside ----

   Each has a terminal of its own, and goes by a number from 0. */

struct inside {
    bool used, let_go;                  /* let go of: nobody wants to know when it ends */
    int line, ends;                     /* its terminal, and something to say when it ends */
    pid_t is;
    char *to_say;                       /* what it hasn't taken yet */
    size_t from, now, room;
};
enum { MOST_INSIDE = 40 };
static struct inside in[MOST_INSIDE];
static struct inside nobody = {.line = -1, .ends = -1};
static struct inside *spoken_to = &nobody;      /* the one that everything here is about */
static char heard[65536];
static long heard_now;

static void speak_to(long which)
{
    spoken_to = which >= 0 && which < MOST_INSIDE ? &in[which] : &nobody;
}

static struct winsize size_of(long across, long down)
{
    return (struct winsize){(unsigned short)down, (unsigned short)across, (unsigned short)(across * cell_wide), (unsigned short)(down * cell_high)};
}

/* Start a program, given as words on lines of their own, or the person's shell if there
   are none. FOLDER is where, or "" for here. Gives its number, or -1. */
static long start_inside(const char *words, const char *folder, long across, long down)
{
    char *copy = strdup(words), *word[256], *rest;
    int n = 0, which = 0;
    while (which < MOST_INSIDE && in[which].used)
        which++;
    if (which == MOST_INSIDE || !copy) {
        free(copy);
        return -1;
    }
    struct inside *t = &in[which];
    for (char *w = strtok_r(copy, "\n", &rest); w && n < 255; w = strtok_r(NULL, "\n", &rest))
        word[n++] = w;
    word[n] = NULL;
    struct winsize size = size_of(across, down);
    *t = (struct inside){.line = -1, .ends = -1};
    t->is = forkpty(&t->line, NULL, NULL, &size);
    if (t->is < 0) {
        free(copy);
        return -1;
    }
    if (t->is == 0) {
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        for (int s = 1; s < 32; s++)
            signal(s, SIG_DFL);
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        setenv("TERM_PROGRAM", "krail", 1);
        unsetenv("COLUMNS");
        unsetenv("LINES");
        if (*folder && chdir(folder)) {
            /* then it stays here */
        }
        if (!n) {
            struct passwd *me = getpwuid(getuid());
            const char *shell_is = getenv("SHELL");
            if (!shell_is || !*shell_is)
                shell_is = me && me->pw_shell && *me->pw_shell ? me->pw_shell : "/bin/sh";
            execlp(shell_is, shell_is, (char *)NULL);
            execl("/bin/sh", "sh", (char *)NULL);
        } else {
            execvp(word[0], word);
        }
        dprintf(2, "\r\n    Refused. %s can't be run. %s\r\n", n ? word[0] : "The shell", strerror(errno));
        _exit(127);
    }
    free(copy);
    t->used = true;
    fcntl(t->line, F_SETFD, FD_CLOEXEC);
    fcntl(t->line, F_SETFL, O_NONBLOCK);
    t->ends = (int)syscall(SYS_pidfd_open, t->is, 0);
    if (t->ends >= 0)
        fcntl(t->ends, F_SETFD, FD_CLOEXEC);
    return which;
}

static struct l66_bytes what_it_said(void) { return (struct l66_bytes){heard, heard_now}; }

static void size_told(long across, long down)
{
    struct winsize size = size_of(across, down);
    if (spoken_to->used && spoken_to->line >= 0)
        ioctl(spoken_to->line, TIOCSWINSZ, &size);
}

static void say_more(struct inside *t)
{
    while (t->line >= 0 && t->now > t->from) {
        ssize_t n = write(t->line, t->to_say + t->from, t->now - t->from);
        if (n < 0)
            break;                      /* it has enough for now */
        t->from += (size_t)n;
    }
    if (t->from == t->now)
        t->from = t->now = 0;
}

/* Hand something to the program, as if it had been typed. */
static void say_inside(const void *data, long length)
{
    struct inside *t = spoken_to;
    if (!t->used || t->line < 0 || length <= 0)
        return;
    if (t->now + (size_t)length > t->room) {
        size_t room = (t->now + (size_t)length) * 2;
        char *more = realloc(t->to_say, room);
        if (!more) {
            l66_refuse("Memory. None left");
            return;
        }
        t->to_say = more;
        t->room = room;
    }
    memcpy(t->to_say + t->now, data, (size_t)length);
    t->now += (size_t)length;
    say_more(t);
}

/* Read what one has written. Gives whether there was anything. */
static bool hear_inside(struct inside *t)
{
    ssize_t n = t->line >= 0 ? read(t->line, heard, sizeof heard) : -1;
    if (n <= 0) {
        if (t->line >= 0 && !(n < 0 && (errno == EAGAIN || errno == EINTR))) {
            close(t->line);             /* nobody has the other end any more */
            t->line = -1;
        }
        return false;
    }
    heard_now = n;
    tell(l66_NEWS_SAID)->inside = t - in;
    return true;
}

/* The program that has the terminal now: the shell, or what it is running. */
static pid_t in_front(void)
{
    pid_t p = spoken_to->used && spoken_to->line >= 0 ? tcgetpgrp(spoken_to->line) : -1;
    return p > 0 ? p : spoken_to->is;   /* 0 if there's none, and that has no name */
}
static bool is_busy(void) { return spoken_to->used && in_front() != spoken_to->is; }

/* What that is called, and the folder it is in. "" if that can't be known. */
static const char *runs_now(void)
{
    static char name[64];
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/comm", (int)in_front());
    FILE *f = fopen(path, "re");
    if (!f || !fgets(name, sizeof name, f))
        *name = 0;
    if (f)
        fclose(f);
    name[strcspn(name, "\n")] = 0;
    for (char *c = name; *c; c++)
        if ((unsigned char)*c < 32 || (unsigned char)*c > 126)
            *c = '?';
    return name;
}
static const char *folder_now(void)
{
    static char folder[4096];
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/cwd", (int)in_front());
    ssize_t n = readlink(path, folder, sizeof folder - 1);
    folder[n > 0 ? n : 0] = 0;
    for (char *c = folder; *c; c++)
        if ((unsigned char)*c > 126)    /* it may not be UTF-8 */
            return "";
    return folder;
}

/* Let go of one, as when its window is closed. It is told, and nothing more is heard. */
static void end_inside(void)
{
    struct inside *t = spoken_to;
    if (!t->used)
        return;
    if (t->line >= 0)
        close(t->line);
    t->line = -1;
    t->let_go = true;
    t->from = t->now = 0;
    if (t->ends < 0) {
        kill(t->is, SIGHUP);
        waitpid(t->is, NULL, WNOHANG);
        t->used = false;
    }
}

/* ---- Beginning ---- */

static void there_is(void *data, struct wl_registry *r, uint32_t name, const char *what, uint32_t version)
{
    (void)data;
#define TAKE(which, face, most) \
    if (!strcmp(what, face.name)) which = wl_registry_bind(r, name, &face, version < most ? version : most)
    TAKE(compositor, wl_compositor_interface, 5);
    TAKE(shm, wl_shm_interface, 1);
    TAKE(shell, xdg_wm_base_interface, 4);
    TAKE(viewporter, wp_viewporter_interface, 1);
    TAKE(scales, wp_fractional_scale_manager_v1_interface, 1);
    TAKE(shapes, wp_cursor_shape_manager_v1_interface, 1);
    TAKE(trims, zxdg_decoration_manager_v1_interface, 1);
    TAKE(copies, wl_data_device_manager_interface, 3);
    TAKE(primaries, zwp_primary_selection_device_manager_v1_interface, 1);
    if (!strcmp(what, wl_seat_interface.name) && !seat)
        seat = wl_registry_bind(r, name, &wl_seat_interface, version < 5 ? version : 5);
#undef TAKE
}
static void there_was(void *data, struct wl_registry *r, uint32_t name) { (void)data, (void)r, (void)name; }
static const struct wl_registry_listener registry_ears = {there_is, there_was};

/* Open a window. NAME is what programs of this kind are called, and TITLE what is written
   above it. False if there is no Wayland here, or not enough of it. */
static bool open_window(const char *name, const char *title)
{
    setlocale(LC_CTYPE, "");
    signal(SIGPIPE, SIG_IGN);
    display = wl_display_connect(NULL);
    if (!display)
        return false;
    wl_registry_add_listener(wl_display_get_registry(display), &registry_ears, NULL);
    wl_display_roundtrip(display);
    if (!compositor || !shm || !shell)
        return false;
    xdg_wm_base_add_listener(shell, &shell_ears, NULL);
    keys_context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    const char *here = setlocale(LC_CTYPE, NULL);
    struct xkb_compose_table *t = xkb_compose_table_new_from_locale(keys_context, here ? here : "C", XKB_COMPOSE_COMPILE_NO_FLAGS);
    composing = t ? xkb_compose_state_new(t, XKB_COMPOSE_STATE_NO_FLAGS) : NULL;
    if (seat) {
        wl_seat_add_listener(seat, &seat_ears, NULL);
        if (copies)
            wl_data_device_add_listener(copier = wl_data_device_manager_get_data_device(copies, seat), &copier_ears, NULL);
        if (primaries)
            zwp_primary_selection_device_v1_add_listener(primary = zwp_primary_selection_device_manager_v1_get_device(primaries, seat), &primary_ears, NULL);
    }
    surface = wl_compositor_create_surface(compositor);
    if (scales && viewporter) {
        viewport = wp_viewporter_get_viewport(viewporter, surface);
        wp_fractional_scale_v1_add_listener(wp_fractional_scale_manager_v1_get_fractional_scale(scales, surface), &scale_ears, NULL);
    }
    role = xdg_wm_base_get_xdg_surface(shell, surface);
    xdg_surface_add_listener(role, &role_ears, NULL);
    window = xdg_surface_get_toplevel(role);
    xdg_toplevel_add_listener(window, &window_ears, NULL);
    xdg_toplevel_set_app_id(window, name);
    xdg_toplevel_set_title(window, title);
    if (trims)
        zxdg_toplevel_decoration_v1_set_mode(zxdg_decoration_manager_v1_get_toplevel_decoration(trims, window), ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    wl_surface_commit(surface);
    while (!configured && wl_display_dispatch(display) >= 0) {
    }
    return configured;
}

static void title_window(const char *title) { xdg_toplevel_set_title(window, title); }

/* ---- Waiting ---- */

static long alarm_at;
static long drawing_since, drawing_took, drawn_at;      /* the last picture */
static void tell_in(long thousandths) { alarm_at = thousandths > 0 ? milliseconds() + thousandths : 0; }

/* The next thing that happens. Nothing at all is done until then. */
static int tw_next(void)
{
    if (now.data) {
        free(now.data);
        now.data = NULL;
    }
    if (drawing_since) {
        drawn_at = milliseconds();
        drawing_took = drawn_at - drawing_since;
        drawing_since = 0;
    }
    for (;;) {
        if (first_news) {
            struct news *n = first_news;
            now = *n;
            first_news = n->after;
            if (!first_news)
                last_news = NULL;
            free(n);
            return now.what;
        }
        long time = milliseconds(), wait = -1;
        if (again.at) {
            if (time >= again.at) {
                again.at = time + repeat_each;
                key_says(again.key, true);
                continue;
            }
            wait = again.at - time;
        }
        if (alarm_at) {
            if (time >= alarm_at) {
                alarm_at = 0;
                now = (struct news){.what = l66_NEWS_TIME_UP};
                return now.what;
            }
            if (wait < 0 || alarm_at - time < wait)
                wait = alarm_at - time;
        }
        /* A program often writes a screenful in several pieces. Leave it a moment to finish,
           but never long enough to be seen. One that writes without end is mostly read, and
           only now and then drawn: nobody could follow every line of it. */
        bool can_draw = wants_drawing && configured && !waits_for_frame;
        if (can_draw && time - wanted_since >= 6 && time - drawn_at >= drawing_took * 3) {
            drawing_since = time;
            now = (struct news){.what = l66_NEWS_DRAW};
            return now.what;
        }
        if (can_draw)
            wait = 1;

        while (wl_display_prepare_read(display))
            wl_display_dispatch_pending(display);
        if (first_news) {
            wl_display_cancel_read(display);
            continue;
        }
        wl_display_flush(display);
        /* One place for the desktop, two for each program, and the rest for pipes. */
        struct pollfd on[1 + 2 * MOST_INSIDE + 32] = {{wl_display_get_fd(display), POLLIN, 0}};
        const int most = (int)(sizeof on / sizeof *on);
        for (int i = 0; i < MOST_INSIDE; i++) {
            on[1 + 2 * i] = (struct pollfd){in[i].used ? in[i].line : -1, (short)(POLLIN | (in[i].now > in[i].from ? POLLOUT : 0)), 0};
            on[2 + 2 * i] = (struct pollfd){in[i].used ? in[i].ends : -1, POLLIN, 0};
        }
        int n = 1 + 2 * MOST_INSIDE;
        for (struct pipe *p = pipes; p && n < most; p = p->after)
            on[n++] = (struct pollfd){p->fd, p->out ? POLLOUT : POLLIN, 0};
        int got = poll(on, (nfds_t)n, (int)wait);
        if (got > 0 && on[0].revents) {
            if (wl_display_read_events(display) < 0 || wl_display_dispatch_pending(display) < 0) {
                now = (struct news){.what = l66_NEWS_CLOSE_ASKED};       /* the desktop has gone */
                return now.what;
            }
        } else {
            wl_display_cancel_read(display);
        }
        if (got == 0 && can_draw) {     /* it has stopped writing */
            drawing_since = time;
            now = (struct news){.what = l66_NEWS_DRAW};
            return now.what;
        }
        if (got <= 0)
            continue;
        /* Begin with another each time, so that a busy one doesn't keep the rest waiting. */
        static int turn;
        bool said = false;
        turn = (turn + 1) % MOST_INSIDE;
        for (int k = 0; k < MOST_INSIDE && !said; k++) {
            int i = (turn + k) % MOST_INSIDE;
            struct inside *t = &in[i];
            if (on[1 + 2 * i].revents & POLLOUT)
                say_more(t);
            if (on[1 + 2 * i].revents & (POLLIN | POLLHUP | POLLERR))
                said = hear_inside(t);
            if (said || !on[2 + 2 * i].revents)
                continue;
            if ((said = hear_inside(t)))        /* it has ended, but not all it wrote has been read */
                continue;
            int code = 0;
            waitpid(t->is, &code, 0);
            close(t->ends);
            if (t->line >= 0)
                close(t->line);
            free(t->to_say);
            bool wanted = !t->let_go;
            *t = (struct inside){.line = -1, .ends = -1};
            if (wanted) {
                struct news *e = tell(l66_NEWS_ENDED);
                e->number = WIFEXITED(code) ? WEXITSTATUS(code) : 128 + WTERMSIG(code);
                e->inside = i;
            }
        }
        if (said)
            continue;
        n = 1 + 2 * MOST_INSIDE;
        for (struct pipe **p = &pipes; *p && n < most; n++) {
            struct pipe *one = *p;
            if (on[n].fd == one->fd && on[n].revents && pipe_go(one)) {
                *p = one->after;
                close(one->fd);
                free(one->data);
                free(one);
            } else {
                p = &one->after;
            }
        }
    }
}

static struct l66_bytes what_was_pasted(void) { return (struct l66_bytes){now.data, now.length}; }

#endif
