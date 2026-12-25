/* A few things in C for calling.l66 to use. */
#include <stdlib.h>

struct counter { long value; };
static void *kept;        /* for calling-inner.l66 */


static struct counter *counter_new(long from)
{
    struct counter *c = from < 0 ? NULL : malloc(sizeof *c);
    if (c)
        c->value = from;
    return c;
}

static void each_of(struct counter *c, void *does)
{
    for (long i = 1; i <= c->value; i++)
        l66_call(does, 2, (long[]){(long)c, i});
}

static long best(long n, void *is_better)
{
    long b = 1;
    for (long i = 2; i <= n; i++)
        if (l66_call(is_better, 2, (long[]){i, b}))
            b = i;
    return b;
}

/* So many bytes, each one more than the last. */
static struct l66_bytes some_bytes(long n)
{
    static unsigned char b[300];
    for (int i = 0; i < 300; i++)
        b[i] = (unsigned char)i;
    return (struct l66_bytes){n ? b : NULL, n};
}

static long sum_of(const void *data, long length)
{
    const unsigned char *b = data;
    long sum = 0;
    while (length--)
        sum += *b++;
    return sum;
}
