/*
 * Pictures, by number: keeping their pixels, and making them the size they are shown at.
 * Where each is and why is decided in LOGIC 66. Part of window.h.
 */
#ifndef MONDAS_PICTURES_H
#define MONDAS_PICTURES_H

#include <png.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum { MOST_ACROSS = 10000 };           /* more than any screen, but still not a trick */

struct picture {
    struct picture *after;
    long id;
    unsigned made;                      /* which one this is, as a number may be used again */
    int wide, high;
    uint32_t *dot;                      /* ARGB, the colour not multiplied */
};
static struct picture *pictures;
static unsigned pictures_made;
static size_t pictures_take;            /* bytes */

static struct picture *picture_at(long id)
{
    for (struct picture *p = pictures; p; p = p->after)
        if (p->id == id)
            return p;
    return NULL;
}

static void picture_forget(long id)
{
    for (struct picture **p = &pictures; *p; p = &(*p)->after)
        if ((*p)->id == id) {
            struct picture *was = *p;
            *p = was->after;
            pictures_take -= (size_t)was->wide * (size_t)was->high * 4;
            free(was->dot);
            free(was);
            return;
        }
}

/* Take these pixels as a picture. They are its own from then on. */
static bool picture_keep(long id, int wide, int high, uint32_t *dot)
{
    struct picture *p = calloc(1, sizeof *p);
    if (!p) {
        free(dot);
        return false;
    }
    picture_forget(id);
    *p = (struct picture){pictures, id, ++pictures_made, wide, high, dot};
    pictures = p;
    pictures_take += (size_t)wide * (size_t)high * 4;
    return true;
}

static long picture_wide(long id) { struct picture *p = picture_at(id); return p ? p->wide : 0; }
static long picture_high(long id) { struct picture *p = picture_at(id); return p ? p->high : 0; }
static long pictures_size(void) { return (long)pictures_take; }

/* Out of base 64, which is how they are sent. This is only for speed: a film is a hundred
   million letters a second. What isn't one of the 64 is passed over. */
static struct l66_bytes uncoded(const void *data, long length)
{
    static uint8_t *out;
    static long room;
    static int8_t is[256];
    if (!is['B'])
        for (int i = 0; i < 256; i++)
            is[i] = (int8_t)(i >= 'A' && i <= 'Z' ? i - 'A' : i >= 'a' && i <= 'z' ? i - 'a' + 26 : i >= '0' && i <= '9' ? i - '0' + 52 : i == '+' ? 62 : i == '/' ? 63 : -1);
    if (length > room) {
        uint8_t *more = realloc(out, (size_t)length);
        if (!more)
            return (struct l66_bytes){out, 0};
        out = more;
        room = length;
    }
    const uint8_t *in_it = data;
    uint32_t so_far = 0;
    long now_at = 0;
    for (long i = 0, bits = 0; i < length; i++) {
        int v = is[in_it[i]];
        if (v < 0)
            continue;
        so_far = so_far << 6 | (uint32_t)v;
        if ((bits += 6) >= 8)
            out[now_at++] = (uint8_t)(so_far >> (bits -= 8));
    }
    return (struct l66_bytes){out, now_at};
}

/* Make one from what a program sent. FORMAT is 24 or 32 for plain colours, so many bits
   each, with their size given, or 100 for a PNG, which says for itself. PACKED ones have
   been through zlib. */
static bool picture_make(long id, long format, long wide, long high, const void *data, long length, bool packed)
{
    uint8_t *open = NULL;
    uint32_t *dot = NULL;
    bool good = false;

    if (format == 100) {
        png_image png = {.version = PNG_IMAGE_VERSION};
        if (packed || !png_image_begin_read_from_memory(&png, data, (size_t)length))
            return false;
        png.format = PNG_FORMAT_BGRA;
        if (png.width <= MOST_ACROSS && png.height <= MOST_ACROSS && (dot = malloc(PNG_IMAGE_SIZE(png))))
            good = png_image_finish_read(&png, NULL, dot, 0, NULL);
        png_image_free(&png);
        if (good)
            return picture_keep(id, (int)png.width, (int)png.height, dot);
        free(dot);
        return false;
    }
    if (wide < 1 || high < 1 || wide > MOST_ACROSS || high > MOST_ACROSS || (format != 24 && format != 32))
        return false;
    size_t each = (size_t)format / 8, size = (size_t)wide * (size_t)high * each;
    const uint8_t *from = data;
    if (packed) {
        uLongf got = size;
        if (!(open = malloc(size)) || uncompress(open, &got, data, (uLong)length) != Z_OK || got != size) {
            free(open);
            return false;
        }
        from = open;
    } else if ((size_t)length < size) {
        return false;
    }
    if ((dot = malloc((size_t)wide * (size_t)high * 4)))
        for (size_t i = 0; i < (size_t)wide * (size_t)high; i++) {
            const uint8_t *q = from + i * each;
            dot[i] = (each == 4 ? (uint32_t)q[3] : 255u) << 24 | (uint32_t)q[0] << 16 | (uint32_t)q[1] << 8 | q[2];
        }
    free(open);
    return dot && picture_keep(id, (int)wide, (int)high, dot);
}

static bool made_plain(long id, long format, long w, long h, const void *data, long length) { return picture_make(id, format, w, h, data, length, false); }
static bool made_packed(long id, long format, long w, long h, const void *data, long length) { return picture_make(id, format, w, h, data, length, true); }

/* ---- Sixels ---- */

/* One being drawn, six dots at a time. It is as large as what has been drawn on it. */
static struct {
    uint32_t *dot;
    int wide, high, room_wide, room_high;
    bool too_much;
} sixel;

static void sixel_begin(void)
{
    free(sixel.dot);
    memset(&sixel, 0, sizeof sixel);
}

/* Six dots down from X and Y, MANY times across. The lowest bit is the top one. */
static void sixel_put(long x, long y, long bits, long many, long colour)
{
    if (x + many > MOST_ACROSS || y + 6 > MOST_ACROSS || x < 0 || y < 0 || many < 1 || sixel.too_much)
        return;
    int w = (int)(x + many), h = (int)y + 6;
    if (w > sixel.room_wide || h > sixel.room_high) {
        int rw = w > sixel.room_wide ? w * 3 / 2 + 64 : sixel.room_wide, rh = h > sixel.room_high ? h * 3 / 2 + 60 : sixel.room_high;
        uint32_t *more = calloc((size_t)rw * (size_t)rh, 4);
        if (!more) {
            sixel.too_much = true;
            return;
        }
        for (int i = 0; i < sixel.high && i < sixel.room_high; i++)
            memcpy(more + (size_t)i * (size_t)rw, sixel.dot + (size_t)i * (size_t)sixel.room_wide, (size_t)sixel.wide * 4);
        free(sixel.dot);
        sixel.dot = more;
        sixel.room_wide = rw;
        sixel.room_high = rh;
    }
    if (w > sixel.wide)
        sixel.wide = w;
    for (int i = 0; i < 6; i++)
        if (bits >> i & 1) {
            uint32_t *row = sixel.dot + (size_t)(y + i) * (size_t)sixel.room_wide;
            for (long k = x; k < x + many; k++)
                row[k] = 0xff000000u | (uint32_t)colour;
            if (y + i + 1 > sixel.high)
                sixel.high = (int)y + i + 1;
        }
}

/* It is finished: a picture like any other. False if nothing was drawn. */
static bool sixel_make(long id)
{
    uint32_t *dot = sixel.wide && sixel.high ? malloc((size_t)sixel.wide * (size_t)sixel.high * 4) : NULL;
    int w = sixel.wide, h = sixel.high;
    for (int y = 0; dot && y < h; y++)
        memcpy(dot + (size_t)y * (size_t)w, sixel.dot + (size_t)y * (size_t)sixel.room_wide, (size_t)w * 4);
    sixel_begin();
    return dot && picture_keep(id, w, h, dot);
}

/* ---- Where they are shown ---- */

struct shown {                          /* all in the screen's dots, from the corner of the page */
    long id;
    unsigned made;
    int sx, sy, sw, sh;                 /* the part of the picture */
    int x, y, w, h;                     /* and where it goes       */
    int way;                            /* 0 behind letters, 1 over them, 2 only in cells that say so */
};
enum { MOST_SHOWN = 256 };
static struct shown showing[MOST_SHOWN], showed[MOST_SHOWN];
static int showing_now, showed_now;
static int show_from, show_to;          /* only between these, down the page */
static struct { int x, y, w, h; } part;
static bool true_colours;

static void begin_pictures(long from, long to)
{
    showing_now = 0;
    show_from = (int)from;
    show_to = (int)to;
}
static void picture_part(long x, long y, long w, long h)
{
    part.x = (int)x;
    part.y = (int)y;
    part.w = (int)w;
    part.h = (int)h;
}
static void show_part(long id, long x, long y, long w, long h, long way)
{
    struct picture *p = picture_at(id);
    if (!p || showing_now == MOST_SHOWN || w < 1 || h < 1 || w > MOST_ACROSS || h > MOST_ACROSS || w * h > 1L << 26 || part.x < 0 || part.y < 0
        || part.w < 1 || part.h < 1 || part.x + part.w > p->wide || part.y + part.h > p->high)
        return;
    showing[showing_now++] = (struct shown){id, p->made, part.x, part.y, part.w, part.h, (int)x, (int)y, (int)w, (int)h, (int)way};
}

/* The part, at the size it is shown at, with its colours multiplied. It is kept as long
   as it goes on being shown. */
struct sized {
    struct sized *after;
    struct shown is;
    uint32_t *dot;
    bool used;
};
static struct sized *sizes_made;

static const uint32_t *sized_for(const struct shown *s)
{
    for (struct sized *z = sizes_made; z; z = z->after)
        if (z->is.id == s->id && z->is.made == s->made && z->is.sx == s->sx && z->is.sy == s->sy && z->is.sw == s->sw && z->is.sh == s->sh
            && z->is.w == s->w && z->is.h == s->h) {
            z->used = true;
            return z->dot;
        }
    struct picture *p = picture_at(s->id);
    struct sized *z = p ? calloc(1, sizeof *z) : NULL;
    if (!z || !(z->dot = malloc((size_t)s->w * (size_t)s->h * 4))) {
        free(z);
        return NULL;
    }
    for (int y = 0; y < s->h; y++)
        for (int x = 0; x < s->w; x++) {
            /* Smaller, it is the middle of all the dots that fall here. Larger, it is
               what lies between the nearest four. */
            uint64_t a = 0, r = 0, g = 0, b = 0, n = 0;
            if (s->sw >= s->w && s->sh >= s->h) {
                int x0 = (int)((int64_t)x * s->sw / s->w), x1 = (int)((int64_t)(x + 1) * s->sw / s->w);
                int y0 = (int)((int64_t)y * s->sh / s->h), y1 = (int)((int64_t)(y + 1) * s->sh / s->h);
                for (int v = y0; v < y1; v++)
                    for (int u = x0; u < x1; u++, n++) {
                        uint32_t c = p->dot[(size_t)(s->sy + v) * (size_t)p->wide + (size_t)(s->sx + u)], k = c >> 24;
                        a += k;
                        r += (c >> 16 & 255) * k;
                        g += (c >> 8 & 255) * k;
                        b += (c & 255) * k;
                    }
            } else {
                double fx = (x + 0.5) * s->sw / s->w - 0.5, fy = (y + 0.5) * s->sh / s->h - 0.5;
                fx = fx < 0 ? 0 : fx;
                fy = fy < 0 ? 0 : fy;
                int x0 = (int)fx, y0 = (int)fy, wx = (int)((fx - x0) * 16), wy = (int)((fy - y0) * 16);
                for (int v = 0; v < 2; v++)
                    for (int u = 0; u < 2; u++) {
                        int px = x0 + u < s->sw ? x0 + u : s->sw - 1, py = y0 + v < s->sh ? y0 + v : s->sh - 1;
                        uint64_t w = (uint64_t)((u ? wx : 16 - wx) * (v ? wy : 16 - wy));
                        uint32_t c = p->dot[(size_t)(s->sy + py) * (size_t)p->wide + (size_t)(s->sx + px)];
                        uint64_t k = (c >> 24) * w;
                        a += k;
                        r += (c >> 16 & 255) * k;
                        g += (c >> 8 & 255) * k;
                        b += (c & 255) * k;
                    }
                n = 256;
            }
            n = n ? n : 1;
            z->dot[(size_t)y * (size_t)s->w + (size_t)x] =
                (uint32_t)(a / n) << 24 | (uint32_t)(r / n / 255) << 16 | (uint32_t)(g / n / 255) << 8 | (uint32_t)(b / n / 255);
        }
    z->is = *s;
    z->used = true;
    z->after = sizes_made;
    sizes_made = z;
    return z->dot;
}

/* Let go of the sizes that nothing is shown at any more. */
static void sizes_over(void)
{
    for (struct sized **z = &sizes_made; *z;) {
        struct sized *one = *z;
        bool still = false;
        for (int i = 0; i < showing_now && !still; i++)
            still = one->is.id == showing[i].id && one->is.made == showing[i].made && one->is.w == showing[i].w && one->is.h == showing[i].h;
        if (still) {
            z = &one->after;
        } else {
            *z = one->after;
            free(one->dot);
            free(one);
        }
    }
}

/* A dot of a picture over whatever is behind it. SHADES are the 256 of the usual hue. */
static inline uint32_t picture_over(uint32_t c, uint32_t behind, const uint32_t *shades)
{
    uint32_t a = c >> 24;
    if (!a)
        return behind;
    if (a == 255)
        return true_colours ? c & 0xffffff : shades[((c >> 16 & 255) * 30 + (c >> 8 & 255) * 50 + (c & 255) * 20) / 100];
    if (!true_colours) {                /* how bright it is, in our own colour */
        uint32_t bright = ((c >> 16 & 255) * 30 + (c >> 8 & 255) * 50 + (c & 255) * 20) * 255 / a / 100;
        uint32_t s = shades[bright > 255 ? 255 : bright];
        c = (s >> 16 & 255) * a / 255 << 16 | (s >> 8 & 255) * a / 255 << 8 | (s & 255) * a / 255;
    }
    uint32_t rest = 255 - a;
    return ((c >> 16 & 255) + (behind >> 16 & 255) * rest / 255) << 16 | ((c >> 8 & 255) + (behind >> 8 & 255) * rest / 255) << 8
         | ((c & 255) + (behind & 255) * rest / 255);
}

#endif
