/*
 * Lettering, as a caption generator's looks on a tube: soft at the edges, with a
 * blue bloom round it. The font has the weight of the beam in it already. A label is drawn once, when its words
 * change, and costs nothing after that.
 */
#ifndef MONDAS_LETTERING_H
#define MONDAS_LETTERING_H

#include <drm_fourcc.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <wlr/interfaces/wlr_buffer.h>

static FT_Face face;
static double scale = 1;         /* how many of the screen's dots make one of ours */

struct picture {                /* pixels that wlroots can show              */
    struct wlr_buffer base;
    uint32_t *pixel;
};

struct label {
    struct wlr_scene_buffer *shown;
    char *words;
    long colour;
    int size, room, margin, wide, high, x, y;
    double scale;               /* the scale it was drawn for                */
};

static void picture_end(struct wlr_buffer *b)
{
    struct picture *p = wl_container_of(b, p, base);
    free(p->pixel);
    free(p);
}

static bool picture_open(struct wlr_buffer *b, uint32_t flags, void **data, uint32_t *format, size_t *stride)
{
    struct picture *p = wl_container_of(b, p, base);
    if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE)
        return false;
    *data = p->pixel;
    *format = DRM_FORMAT_ARGB8888;
    *stride = (size_t)b->width * 4;
    return true;
}

static void picture_shut(struct wlr_buffer *b) { (void)b; }

static const struct wlr_buffer_impl picture_impl = {
    .destroy = picture_end, .begin_data_ptr_access = picture_open, .end_data_ptr_access = picture_shut,
};

static bool use_font(const char *file)
{
    FT_Library library;
    return !FT_Init_FreeType(&library) && !FT_New_Face(library, file, 0, &face);
}

/* The next character of some UTF-8, or 0 at the end. Whatever isn't UTF-8 is
   given as U+FFFD, one byte at a time. */
static uint32_t next_character(const char **at)
{
    const unsigned char *s = (const unsigned char *)*at;
    int more = *s < 0x80 ? 0 : (*s & 0xe0) == 0xc0 ? 1 : (*s & 0xf0) == 0xe0 ? 2 : (*s & 0xf8) == 0xf0 ? 3 : -1;
    uint32_t c = more <= 0 ? *s : *s & (0x3f >> more);

    if (!*s)
        return 0;
    for (int i = 1; i <= more; i++) {
        if ((s[i] & 0xc0) != 0x80) {
            more = -1;
            break;
        }
        c = c << 6 | (s[i] & 0x3f);
    }
    if (more == -1 || c > 0x10ffff || (c >= 0xd800 && c < 0xe000) || (more && c < (uint32_t[]){0, 0x80, 0x800, 0x10000}[more])) {
        ++*at;
        return 0xfffd;
    }
    *at += more + 1;
    return c;
}

/* The generator had no such marks, so use the nearest it did have. */
static uint32_t nearest(uint32_t c)
{
    switch (c) {
    case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: return '-';
    case 0x2018: case 0x2019: return '\'';
    case 0x201c: case 0x201d: return '"';
    case 0x2022: case 0x2026: return '.';
    case 0x00a0: return ' ';
    }
    return FT_Get_Char_Index(face, c) ? c : '?';
}

/* Average each point with those within `r` of it, along one line. */
static void blur_line(uint8_t *a, uint8_t *copy, int n, int step, int r)
{
    int sum = 0;
    for (int i = 0; i < n; i++)
        copy[i] = a[i * step];
    for (int i = 0; i < r && i < n; i++)
        sum += copy[i];
    for (int i = 0; i < n; i++) {
        sum += i + r < n ? copy[i + r] : 0;
        a[i * step] = (uint8_t)(sum / (2 * r + 1));
        sum -= i - r >= 0 ? copy[i - r] : 0;
    }
}

/* Blur a whole picture, both ways, as often as asked. */
static void blur(uint8_t *a, uint8_t *copy, int wide, int high, int r, int times)
{
    while (r > 0 && times--) {
        for (int y = 0; y < high; y++)
            blur_line(a + y * wide, copy, wide, 1, r);
        for (int x = 0; x < wide; x++)
            blur_line(a + x, copy, high, wide, r);
    }
}

static struct label *label_new(struct wlr_scene_tree *in, long size)
{
    struct label *l = calloc(1, sizeof *l);
    if (!l || size < 6 || size > 400)
        return NULL;
    l->size = (int)size;
    l->margin = l->size / 3;
    l->shown = wlr_scene_buffer_create(in, NULL);
    return l;
}

static void label_put(struct label *l, int x, int y)
{
    l->x = x;
    l->y = y;
    wlr_scene_node_set_position(&l->shown->node, x - l->margin, y - l->margin);
}

/* Write words on a label, on as many lines as they have. A line with more than
   `room` for it is cut short. */
static void label_write(struct label *l, const char *words, long colour, int room)
{
    if (l->words && !strcmp(l->words, words) && l->colour == colour && l->room == room && l->scale == scale)
        return;
    free(l->words);
    l->words = strdup(words);
    l->colour = colour;
    l->room = room;
    l->scale = scale;

    /* From here on everything is in the screen's own dots, so that the letters
       are as sharp as it can show. */
    int dots = (int)(l->size * scale + 0.5), margin = (int)(l->margin * scale + 0.5);
    FT_Set_Pixel_Sizes(face, 0, (unsigned)dots);
    room = (int)(room * scale);
    int step = FT_Load_Char(face, '0', FT_LOAD_NO_BITMAP) ? 0 : (int)((face->glyph->advance.x + 32) >> 6);
    int down = dots * 11 / 10, most = step > 0 ? room / step : 0, lines = 1, longest = 0, n = 0;
    for (const char *s = words; *s;) {
        uint32_t c = next_character(&s);
        if (c == '\n')
            lines++, n = 0;
        else if (++n > longest)
            longest = n;
    }
    if (longest > most)
        longest = most;
    l->wide = (int)(longest * step / scale + 0.999);
    l->high = (int)(lines * down / scale + 0.999);
    if (longest <= 0) {
        wlr_scene_buffer_set_buffer(l->shown, NULL);
        return;
    }

    /* Scales go up in quarters, so a multiple of four of our dots is always a
       whole number of the screen's. */
    int out_wide = (l->wide + 2 * l->margin + 7) / 4 * 4, out_high = (l->high + 2 * l->margin + 7) / 4 * 4;
    int wide = (int)(out_wide * scale + 0.5), high = (int)(out_high * scale + 0.5);
    size_t size = (size_t)wide * (size_t)high;
    uint8_t *ink = calloc(size, 1), *glow = malloc(size), *line = malloc((size_t)(wide > high ? wide : high));
    struct picture *p = calloc(1, sizeof *p);
    if (p)
        p->pixel = malloc(size * 4);
    if (!ink || !glow || !line || !p || !p->pixel) {
        l66_refuse("Memory. None left");
        return;
    }

    int row = 0, column = 0;
    for (const char *s = words; *s;) {
        uint32_t c = next_character(&s);
        if (c == '\n') {
            row++, column = 0;
            continue;
        }
        const char *rest = s;
        uint32_t after = next_character(&rest);
        if (column >= most)
            continue;
        if (column >= most - 2 && most > 4) {           /* does the rest of the line fit? */
            int left = 0;
            for (const char *t = s; *t && *t != '\n'; left++)
                next_character(&t);
            if (column + left >= most || (column == most - 1 && after && after != '\n'))
                c = '.';
        }
        if (c < 32)
            c = ' ';
        if (!FT_Load_Char(face, nearest(c), FT_LOAD_NO_BITMAP | FT_LOAD_NO_HINTING)) {
            FT_GlyphSlot g = face->glyph;
            if (!FT_Render_Glyph(g, FT_RENDER_MODE_NORMAL)) {
                int x0 = margin + column * step + g->bitmap_left;
                int y0 = margin + row * down + dots * 7 / 8 - g->bitmap_top;
                for (int y = 0; y < (int)g->bitmap.rows; y++)
                    for (int x = 0; x < (int)g->bitmap.width; x++)
                        if (x0 + x >= 0 && x0 + x < wide && y0 + y >= 0 && y0 + y < high) {
                            uint8_t v = g->bitmap.buffer[y * g->bitmap.pitch + x], *to = &ink[(y0 + y) * wide + x0 + x];
                            if (v > *to)
                                *to = v;
                        }
            }
        }
        column++;
    }

    /* The beam is as wide for a large mark as for a heading. */
    int beam = dots < (int)(48 * scale) ? dots : (int)(48 * scale);
    blur(ink, line, wide, high, beam / 48, 1);          /* the spot isn't a sharp one */
    memcpy(glow, ink, size);
    blur(glow, line, wide, high, beam / 12 + 1, 3);     /* and it lights the glass    */
    int red = (int)(colour >> 16 & 255), green = (int)(colour >> 8 & 255), blue = (int)(colour & 255);
    for (size_t i = 0; i < size; i++) {
        int a = ink[i], lit = glow[i] * green / 128;                    /* dim letters bloom less */
        int g = (lit > 255 ? 255 : lit) * (255 - a) / 255 * 7 / 8;
        uint32_t A = (uint32_t)(a + g), R = (uint32_t)((red * a + 0x16 * g) / 255),
                 G = (uint32_t)((green * a + 0x52 * g) / 255), B = (uint32_t)((blue * a + 0xd2 * g) / 255);
        p->pixel[i] = A << 24 | R << 16 | G << 8 | B;
    }
    free(ink);
    free(glow);
    free(line);
    wlr_buffer_init(&p->base, &picture_impl, wide, high);
    wlr_scene_buffer_set_buffer(l->shown, &p->base);
    wlr_scene_buffer_set_dest_size(l->shown, out_wide, out_high);
    wlr_buffer_drop(&p->base);
    label_put(l, l->x, l->y);
}

/* What a program says, made fit to use: one line, and always UTF-8. */
static const char *clean(const char *words)
{
    static char out[256];
    size_t n = 0;
    while (words && *words && n < sizeof out - 5) {
        const char *from = words;
        uint32_t c = next_character(&words);
        if (c == 0xfffd || c < 32 || c == 127)
            out[n++] = c == 0xfffd ? '?' : ' ';
        else
            while (from < words)
                out[n++] = *from++;
    }
    out[n] = 0;
    return out;
}

#endif
