/*
 * Characters that are drawings and have to meet at the edges: lines and boxes, blocks,
 * and the dots of Braille. A font can't make them fit cells of every size, so they are
 * worked out here instead.
 */
#ifndef MONDAS_SHAPES_H
#define MONDAS_SHAPES_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

/* U+2500 to U+257F, six digits each. How heavy it is to the left, right, up and down: 0
   for nothing, 1 light, 2 heavy, 3 double. Then how many dashes it is cut into, and then
   what else it can be: 1 and 2 slope one way or the other, 3 both, and 4 is a curve. */
static const char boxes[] =
    "110000" "220000" "001100" "002200" "110030" "220030" "001130" "002230"
    "110040" "220040" "001140" "002240" "010100" "020100" "010200" "020200"
    "100100" "200100" "100200" "200200" "011000" "021000" "012000" "022000"
    "101000" "201000" "102000" "202000" "011100" "021100" "012100" "011200"
    "012200" "022100" "021200" "022200" "101100" "201100" "102100" "101200"
    "102200" "202100" "201200" "202200" "110100" "210100" "120100" "220100"
    "110200" "210200" "120200" "220200" "111000" "211000" "121000" "221000"
    "112000" "212000" "122000" "222000" "111100" "211100" "121100" "221100"
    "112100" "111200" "112200" "212100" "122100" "211200" "121200" "222100"
    "221200" "212200" "122200" "222200" "110020" "220020" "001120" "002220"
    "330000" "003300" "030100" "010300" "030300" "300100" "100300" "300300"
    "031000" "013000" "033000" "301000" "103000" "303000" "031100" "013300"
    "033300" "301100" "103300" "303300" "330100" "110300" "330300" "331000"
    "113000" "333000" "331100" "113300" "333300" "010104" "100104" "101004"
    "011004" "000001" "000002" "000003" "100000" "001000" "010000" "000100"
    "200000" "002000" "020000" "000200" "120000" "001200" "210000" "002100";

struct plate {                          /* where a shape is being drawn */
    uint8_t *at;
    int wide, high, stride;
};

static void fill(struct plate *p, int x0, int y0, int x1, int y1, uint8_t v)
{
    for (int y = y0 < 0 ? 0 : y0; y < y1 && y < p->high; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x1 && x < p->wide; x++)
            if (p->at[y * p->stride + x] < v)
                p->at[y * p->stride + x] = v;
}

/* One arm of a box: `thick` across, from an edge to `past` beyond the middle. Its middle
   line is the cell's own. `along` is true for left and right, and `to_end` for right
   and down. */
static void arm(struct plate *p, bool along, bool to_end, int thick, int past, uint8_t v)
{
    int length = along ? p->wide : p->high, side = along ? p->high : p->wide;
    int from = to_end ? length / 2 - past : 0, to = to_end ? length : length / 2 + past, a = side / 2 - thick / 2;

    for (int j = a < 0 ? 0 : a; j < a + thick && j < side; j++)
        for (int i = from < 0 ? 0 : from; i < to && i < length; i++)
            p->at[along ? j * p->stride + i : i * p->stride + j] = v;
}

/* A line that isn't straight across: each point is as dark as it is near. */
static void stroke(struct plate *p, double (*away)(double, double, double, double), double thin)
{
    for (int y = 0; y < p->high; y++)
        for (int x = 0; x < p->wide; x++) {
            double d = thin / 2 + 0.5 - away(x + 0.5, y + 0.5, p->wide, p->high);
            uint8_t v = (uint8_t)(d <= 0 ? 0 : d >= 1 ? 255 : d * 255);
            if (v > p->at[y * p->stride + x])
                p->at[y * p->stride + x] = v;
        }
}

static double rising(double x, double y, double w, double h) { return fabs(x * h + y * w - w * h) / hypot(w, h); }
static double falling(double x, double y, double w, double h) { return fabs(x * h - y * w) / hypot(w, h); }

/* A quarter of a circle between two arms, and what is left of each. The corner that it
   bends round is where the signs say. */
static int bend_x, bend_y;
static double bent(double x, double y, double w, double h)
{
    double r = w / 2, u = (x - floor(w / 2) - 0.5) * bend_x, v = (y - floor(h / 2) - 0.5) * bend_y;
    if (u >= r)
        return fabs(v);
    if (v >= r)
        return fabs(u);
    return fabs(hypot(u - r, v - r) - r);
}

static void draw_box(struct plate *p, int c)
{
    const char *b = boxes + (c - 0x2500) * 6;
    int left = b[0] - '0', right = b[1] - '0', up = b[2] - '0', down = b[3] - '0', dashes = b[4] - '0', other = b[5] - '0';
    int thin = p->wide > 7 ? (p->wide + 2) / 5 : 1;            /* as the letters' strokes are */

    if (other == 1 || other == 3)
        stroke(p, rising, thin);
    if (other == 2 || other == 3)
        stroke(p, falling, thin);
    if (other == 4) {
        bend_x = right ? 1 : -1;
        bend_y = down ? 1 : -1;
        stroke(p, bent, thin);
    }
    if (other)
        return;
    int weight[4] = {left, right, up, down}, across = 0;
    for (int i = 0; i < 4; i++) {
        int t = weight[i] == 0 ? 0 : weight[i] == 3 ? thin * 3 : thin * weight[i];
        across = t > across ? t : across;               /* all reach as far as the thickest is wide */
    }
    /* A double line is a thick one with its middle taken out again. What is taken out is
       open to that of the others, so that they turn and cross as they should. */
    for (int i = 0; i < 4; i++)
        if (weight[i] == 3)
            arm(p, i < 2, i & 1, thin * 3, thin * 3 / 2, 255);
    for (int i = 0; i < 4; i++)
        if (weight[i] == 3)
            arm(p, i < 2, i & 1, thin, thin / 2, 0);
    for (int i = 0; i < 4; i++)
        if (weight[i] == 1 || weight[i] == 2)
            arm(p, i < 2, i & 1, thin * weight[i], (across + 1) / 2, 255);
    for (int i = 1; dashes && i <= dashes; i++) {        /* cut out a gap after each */
        int gap = (left ? p->wide : p->high) / (dashes * 3) + 1, at = (left ? p->wide : p->high) * i / dashes - gap;
        for (int y = left ? 0 : at; y < (left ? p->high : at + gap) && y < p->high; y++)
            for (int x = left ? at : 0; x < (left ? at + gap : p->wide) && x < p->wide; x++)
                p->at[y * p->stride + x] = 0;
    }
}

/* Draw one of those characters, or say that it isn't one. */
static bool draw_shape(struct plate *p, uint32_t c)
{
    int w = p->wide, h = p->high;
    if (c >= 0x2500 && c < 0x2580) {
        draw_box(p, (int)c);
    } else if (c == 0x2580) {
        fill(p, 0, 0, w, h / 2, 255);
    } else if (c > 0x2580 && c <= 0x2588) {
        fill(p, 0, h - h * (int)(c - 0x2580) / 8, w, h, 255);
    } else if (c > 0x2588 && c < 0x2590) {
        fill(p, 0, 0, w * (int)(0x2590 - c) / 8, h, 255);
    } else if (c == 0x2590) {
        fill(p, w / 2, 0, w, h, 255);
    } else if (c > 0x2590 && c <= 0x2593) {
        fill(p, 0, 0, w, h, (uint8_t)(64 * (c - 0x2590)));
    } else if (c == 0x2594) {
        fill(p, 0, 0, w, h / 8, 255);
    } else if (c == 0x2595) {
        fill(p, w - w / 8, 0, w, h, 255);
    } else if (c > 0x2595 && c < 0x25a0) {              /* quarters: 1 and 2 above, 4 and 8 below */
        static const uint8_t which[] = {4, 8, 1, 13, 9, 7, 11, 2, 6, 14};
        int q = which[c - 0x2596];
        if (q & 1) fill(p, 0, 0, w / 2, h / 2, 255);
        if (q & 2) fill(p, w / 2, 0, w, h / 2, 255);
        if (q & 4) fill(p, 0, h / 2, w / 2, h, 255);
        if (q & 8) fill(p, w / 2, h / 2, w, h, 255);
    } else if (c >= 0x2800 && c < 0x2900) {
        static const uint8_t bit[4][2] = {{1, 8}, {2, 16}, {4, 32}, {64, 128}};
        int dot = w / 5 > 0 ? w / 5 : 1;
        for (int y = 0; y < 4; y++)
            for (int x = 0; x < 2; x++)
                if ((c - 0x2800) & bit[y][x]) {
                    int at_x = w * (2 * x + 1) / 4 - dot / 2, at_y = h * (2 * y + 1) / 8 - dot / 2;
                    fill(p, at_x, at_y, at_x + dot, at_y + dot, 255);
                }
    } else {
        return false;
    }
    return true;
}

#endif
