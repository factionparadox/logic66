/* A few things in C for calling.l66 to use. */
#include <stdlib.h>

struct counter { long value; };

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

static long sum_of(const void *data, long length)
{
    const unsigned char *b = data;
    long sum = 0;
    while (length--)
        sum += *b++;
    return sum;
}
