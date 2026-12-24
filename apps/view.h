/*
 * Reading pictures, and making the part of one that is looked at the size it is shown at.
 */
#ifndef MONDAS_VIEW_H
#define MONDAS_VIEW_H

#include <fcntl.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <jpeglib.h>
#include <png.h>
#include <webp/decode.h>

static uint8_t *dots;                   /* red, green, blue and how solid */
static int wide_is, high_is;
enum { MOST = 30000 };

struct jpeg_trouble {
    struct jpeg_error_mgr usual;
    jmp_buf back;
};
static void jpeg_stops(j_common_ptr c) { longjmp(((struct jpeg_trouble *)c->err)->back, 1); }
static void jpeg_says(j_common_ptr c) { (void)c; }

/* Which way up a camera held it: 1 to 8, as Exif has it. */
static int way_up(const uint8_t *d, size_t n)
{
    if (n < 14 || memcmp(d, "Exif\0\0", 6))
        return 1;
    d += 6;
    n -= 6;
    bool small_first = d[0] == 'I';
#define TWO(at) ((at) + 2 <= n ? small_first ? d[at] | d[(at) + 1] << 8 : d[at] << 8 | d[(at) + 1] : 0)
#define FOUR(at) (small_first ? (size_t)TWO(at) | (size_t)TWO((at) + 2) << 16 : (size_t)TWO(at) << 16 | (size_t)TWO((at) + 2))
    size_t at = FOUR(4);
    if (at > n)
        return 1;
    for (int i = 0, many = TWO(at); i < many; i++)
        if (TWO(at + 2 + (size_t)i * 12) == 0x112) {
            int v = TWO(at + 2 + (size_t)i * 12 + 8);
            return v >= 1 && v <= 8 ? v : 1;
        }
#undef TWO
#undef FOUR
    return 1;
}

static void set_upright(int way)
{
    if (way == 1)
        return;
    int w = way > 4 ? high_is : wide_is, h = way > 4 ? wide_is : high_is;
    uint8_t *now = malloc((size_t)w * (size_t)h * 4);
    if (!now)
        return;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int u = way > 4 ? y : x, v = way > 4 ? x : y;
            if (way == 2 || way == 3 || way == 7 || way == 8)
                u = wide_is - 1 - u;
            if (way == 3 || way == 4 || way == 6 || way == 7)
                v = high_is - 1 - v;
            memcpy(now + ((size_t)y * (size_t)w + (size_t)x) * 4, dots + ((size_t)v * (size_t)wide_is + (size_t)u) * 4, 4);
        }
    free(dots);
    dots = now;
    wide_is = w;
    high_is = h;
}

static bool read_jpeg(const uint8_t *d, size_t n)
{
    struct jpeg_decompress_struct c;
    struct jpeg_trouble t;
    uint8_t *volatile row = NULL;
    c.err = jpeg_std_error(&t.usual);
    t.usual.error_exit = jpeg_stops;
    t.usual.output_message = jpeg_says;
    if (setjmp(t.back)) {
        jpeg_destroy_decompress(&c);
        free(row);
        return false;
    }
    jpeg_create_decompress(&c);
    jpeg_mem_src(&c, d, n);
    jpeg_save_markers(&c, JPEG_APP0 + 1, 0xffff);
    jpeg_read_header(&c, TRUE);
    c.out_color_space = JCS_RGB;
    jpeg_start_decompress(&c);
    wide_is = (int)c.output_width;
    high_is = (int)c.output_height;
    if (wide_is > MOST || high_is > MOST || !(dots = malloc((size_t)wide_is * (size_t)high_is * 4)) || !(row = malloc((size_t)wide_is * 3)))
        longjmp(t.back, 1);
    while (c.output_scanline < c.output_height) {
        uint8_t *to = dots + (size_t)c.output_scanline * (size_t)wide_is * 4, *r = row;
        jpeg_read_scanlines(&c, &r, 1);
        for (int x = 0; x < wide_is; x++) {
            memcpy(to + x * 4, r + x * 3, 3);
            to[x * 4 + 3] = 255;
        }
    }
    int way = c.marker_list ? way_up(c.marker_list->data, c.marker_list->data_length) : 1;
    jpeg_finish_decompress(&c);
    jpeg_destroy_decompress(&c);
    free(row);
    set_upright(way);
    return true;
}

static bool read_png(const uint8_t *d, size_t n)
{
    png_image p = {.version = PNG_IMAGE_VERSION};
    if (!png_image_begin_read_from_memory(&p, d, n))
        return false;
    p.format = PNG_FORMAT_RGBA;
    bool good = p.width <= MOST && p.height <= MOST && (dots = malloc(PNG_IMAGE_SIZE(p))) && png_image_finish_read(&p, NULL, dots, 0, NULL);
    wide_is = (int)p.width;
    high_is = (int)p.height;
    png_image_free(&p);
    return good;
}

/* Read one, whatever sort it is. */
static bool picture_read(const char *name)
{
    struct stat is;
    bool good = false;
    int fd = open(name, O_RDONLY | O_CLOEXEC);
    free(dots);
    dots = NULL;
    wide_is = high_is = 0;
    if (fd < 0)
        return false;
    if (fstat(fd, &is) == 0 && S_ISREG(is.st_mode) && is.st_size > 12) {
        size_t n = (size_t)is.st_size;
        const uint8_t *d = mmap(NULL, n, PROT_READ, MAP_PRIVATE, fd, 0);
        if (d != MAP_FAILED) {
            if (d[0] == 0xff && d[1] == 0xd8) {
                good = read_jpeg(d, n);
            } else if (!memcmp(d, "\x89PNG", 4)) {
                good = read_png(d, n);
            } else if (!memcmp(d, "RIFF", 4) && !memcmp(d + 8, "WEBP", 4)) {
                uint8_t *got = WebPDecodeRGBA(d, n, &wide_is, &high_is);
                good = got && (dots = malloc((size_t)wide_is * (size_t)high_is * 4));
                if (good)
                    memcpy(dots, got, (size_t)wide_is * (size_t)high_is * 4);
                WebPFree(got);
            }
            munmap((void *)d, n);
        }
    }
    close(fd);
    if (!good) {
        free(dots);
        dots = NULL;
        wide_is = high_is = 0;
    }
    return good;
}
static long picture_across(void) { return wide_is; }
static long picture_down(void) { return high_is; }

/* The part from X and Y, SW by SH, as a file that is W by H. The terminal removes it. */
static const char *picture_sized(long xy, long swh, long wh)
{
    static char name[64];
    long sx = xy >> 20, sy = xy & 0xfffff, sw = swh >> 20, sh = swh & 0xfffff, w = wh >> 20, h = wh & 0xfffff;
    size_t size = (size_t)w * (size_t)h * 4;
    if (!dots || w < 1 || h < 1 || sw < 1 || sh < 1 || sx + sw > wide_is || sy + sh > high_is)
        return "";
    snprintf(name, sizeof name, "/tmp/tty-graphics-protocol-XXXXXX");
    int fd = mkstemp(name);
    uint8_t *out = fd >= 0 ? malloc(size) : NULL;
    if (!out) {
        if (fd >= 0) {
            close(fd);
            unlink(name);
        }
        return "";
    }
    for (long y = 0; y < h; y++)
        for (long x = 0; x < w; x++) {
            /* The middle of all the dots that fall here, or the one that does. */
            long x0 = sx + x * sw / w, x1 = sx + (x + 1) * sw / w, y0 = sy + y * sh / h, y1 = sy + (y + 1) * sh / h;
            uint64_t a = 0, c[3] = {0, 0, 0}, n = 0;
            x1 = x1 > x0 ? x1 : x0 + 1;
            y1 = y1 > y0 ? y1 : y0 + 1;
            for (long v = y0; v < y1; v++) {
                const uint8_t *d = dots + ((size_t)v * (size_t)wide_is + (size_t)x0) * 4;
                for (long u = x0; u < x1; u++, d += 4, n++) {
                    a += d[3];
                    for (int k = 0; k < 3; k++)
                        c[k] += (uint64_t)d[k] * d[3];
                }
            }
            uint8_t *to = out + ((size_t)y * (size_t)w + (size_t)x) * 4;
            for (int k = 0; k < 3; k++)
                to[k] = a ? (uint8_t)(c[k] / a) : 0;
            to[3] = (uint8_t)(a / n);
        }
    for (size_t at = 0; at < size;) {
        ssize_t n = write(fd, out + at, size - at);
        if (n <= 0)
            break;
        at += (size_t)n;
    }
    free(out);
    close(fd);
    return name;
}

/* How large the terminal is in dots, if it says: across times 2^20, and down. */
static long terminal_dots(void)
{
    struct winsize w;
    return ioctl(1, TIOCGWINSZ, &w) == 0 ? (long)w.ws_xpixel << 20 | w.ws_ypixel : 0;
}

#endif
