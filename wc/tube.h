/*
 * How a tube shows a letter: soft at the edges, and with light in the glass round it.
 * The compositor's lettering and the terminal's are both made with this, so that they
 * look the same.
 */
#ifndef MONDAS_TUBE_H
#define MONDAS_TUBE_H

#include <stdint.h>
#include <string.h>

/* The colour that the glass is lit in. */
enum { GLASS_RED = 0x16, GLASS_GREEN = 0x52, GLASS_BLUE = 0xd2 };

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

/* Make some letters into light. `ink` has them, and is softened. `glow` gets what there
   is round them. `line` is room to work in, as long as the longer side. */
static void light(uint8_t *ink, uint8_t *glow, uint8_t *line, int wide, int high, int beam)
{
    blur(ink, line, wide, high, beam / 48, 1);          /* the spot isn't a sharp one */
    memcpy(glow, ink, (size_t)wide * (size_t)high);
    blur(glow, line, wide, high, beam / 12 + 1, 3);     /* and it lights the glass    */
}

/* How much glow shows at a point that has `ink` too. Dim letters bloom less, and how
   much green is in one is near enough how bright it is. */
static inline int bloom(int ink, int glow, int green)
{
    int lit = glow * green / 128;
    return (lit > 255 ? 255 : lit) * (255 - ink) / 255 * 7 / 8;
}

#endif
