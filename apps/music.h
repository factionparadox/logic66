/*
 * Playing music: libsndfile reads it, and whatever does PulseAudio's part takes it. A
 * thread keeps two seconds ahead, so that the processor can sleep meanwhile, and goes from
 * one piece to the next without a gap. Which one is next is decided in LOGIC 66.
 */
#ifndef MONDAS_MUSIC_H
#define MONDAS_MUSIC_H

#include <pthread.h>
#include <pulse/error.h>
#include <pulse/simple.h>
#include <signal.h>
#include <sndfile.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t held = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t something = PTHREAD_COND_INITIALIZER;
static SNDFILE *piece, *after;          /* the one that plays, and the one after it */
static SF_INFO about, about_after;
static pa_simple *way_out;
static SF_INFO goes_out;                /* what that was opened for */
static bool plays, thread_runs;
static sf_count_t given;                /* how far into the piece has been handed over */
static long started;                    /* how many pieces have begun */
static bool is_over;                    /* there was nothing after the last */
static unsigned turn;                   /* goes up when what was read is no longer wanted */
static double gain = 1;
static char wrong[200];

static double behind_seconds(void)
{
    int e;
    pa_usec_t t = way_out ? pa_simple_get_latency(way_out, &e) : 0;
    return t == (pa_usec_t)-1 ? 0 : (double)t / 1e6;
}

/* What has been handed over but not heard is thrown away, and read again if need be. */
static void take_back(void)
{
    int e;
    if (!piece || !way_out)
        return;
    sf_count_t heard = given - (sf_count_t)(behind_seconds() * about.samplerate);
    turn++;
    pa_simple_flush(way_out, &e);
    given = sf_seek(piece, heard < 0 ? 0 : heard, SEEK_SET);
}

static void *play_on(void *none)
{
    enum { FRAMES = 8192 };
    float *room = malloc(FRAMES * 8 * sizeof *room);
    (void)none;
    pthread_mutex_lock(&held);
    while (room) {
        int e = 0;
        while (!piece || !plays)
            pthread_cond_wait(&something, &held);
        if (!way_out || goes_out.samplerate != about.samplerate || goes_out.channels != about.channels) {
            pa_sample_spec how = {PA_SAMPLE_FLOAT32NE, (uint32_t)about.samplerate, (uint8_t)about.channels};
            uint32_t second = (uint32_t)pa_bytes_per_second(&how);
            pa_buffer_attr ahead = {(uint32_t)-1, second * 2, second / 2, second / 2, (uint32_t)-1};
            pa_simple *was = way_out;
            way_out = NULL;
            pthread_mutex_unlock(&held);
            if (was) {
                pa_simple_drain(was, &e);
                pa_simple_free(was);
            }
            pa_simple *now = pa_simple_new(NULL, "Music", PA_STREAM_PLAYBACK, NULL, "Music", &how, NULL, &ahead, &e);
            pthread_mutex_lock(&held);
            way_out = now;
            goes_out = about;
            if (!now) {
                snprintf(wrong, sizeof wrong, "It can't be heard. %s", pa_strerror(e));
                plays = false;
            }
            continue;
        }
        unsigned mine = turn;
        sf_count_t n = sf_readf_float(piece, room, FRAMES);
        if (n <= 0) {
            sf_close(piece);
            piece = after;
            about = about_after;
            after = NULL;
            given = 0;
            if (piece) {
                started++;
            } else {
                pa_simple *out = way_out;
                pthread_mutex_unlock(&held);
                pa_simple_drain(out, &e);
                pthread_mutex_lock(&held);
                if (!piece) {
                    is_over = true;
                    plays = false;
                }
            }
            continue;
        }
        given += n;
        for (sf_count_t i = 0; i < n * about.channels; i++)
            room[i] *= (float)gain;
        size_t size = (size_t)n * (size_t)about.channels * sizeof *room;
        pa_simple *out = way_out;
        pthread_mutex_unlock(&held);
        int bad = mine == turn ? pa_simple_write(out, room, size, &e) : 0;
        pthread_mutex_lock(&held);
        if (bad < 0) {
            snprintf(wrong, sizeof wrong, "It can't be heard. %s", pa_strerror(e));
            pa_simple_free(way_out);
            way_out = NULL;
            plays = false;
        }
    }
    pthread_mutex_unlock(&held);
    return NULL;
}

static SNDFILE *opened(const char *name, SF_INFO *what)
{
    memset(what, 0, sizeof *what);
    SNDFILE *f = sf_open(name, SFM_READ, what);
    if (f && (what->channels > 8 || what->channels < 1 || what->samplerate < 1)) {
        sf_close(f);
        f = NULL;
    }
    return f;
}

/* Begin with this one, now. */
static bool play_file(const char *name)
{
    SF_INFO what;
    int e;
    SNDFILE *f = opened(name, &what);
    if (!f)
        return false;
    pthread_mutex_lock(&held);
    if (way_out)
        pa_simple_flush(way_out, &e);
    if (piece)
        sf_close(piece);
    if (after)
        sf_close(after);
    piece = f;
    after = NULL;
    about = what;
    given = 0;
    turn++;
    started++;
    is_over = false;
    plays = true;
    *wrong = 0;
    if (!thread_runs) {
        pthread_t t;
        sigset_t all, was;
        sigfillset(&all);
        pthread_sigmask(SIG_SETMASK, &all, &was);
        thread_runs = pthread_create(&t, NULL, play_on, NULL) == 0;
        pthread_sigmask(SIG_SETMASK, &was, NULL);
    }
    pthread_cond_signal(&something);
    pthread_mutex_unlock(&held);
    return true;
}

/* And go on with this one, or with nothing for "". */
static bool then_file(const char *name)
{
    SF_INFO what = {0};
    SNDFILE *f = *name ? opened(name, &what) : NULL;
    pthread_mutex_lock(&held);
    if (after)
        sf_close(after);
    after = f;
    about_after = what;
    pthread_mutex_unlock(&held);
    return f || !*name;
}

static void hold_music(bool hold)
{
    pthread_mutex_lock(&held);
    if (hold && plays) {
        plays = false;
        take_back();
    } else if (!hold && piece) {
        plays = true;
        pthread_cond_signal(&something);
    }
    pthread_mutex_unlock(&held);
}
static bool music_plays(void) { return plays; }
static bool music_over(void) { return is_over; }
static long music_started(void) { return started; }
static const char *music_wrong(void)
{
    static char said[sizeof wrong];
    pthread_mutex_lock(&held);
    memcpy(said, wrong, sizeof said);
    *wrong = 0;
    pthread_mutex_unlock(&held);
    return said;
}

/* In seconds: where it is, and how long it is. */
static long music_at(void)
{
    pthread_mutex_lock(&held);
    double t = piece ? (double)given / about.samplerate - (plays ? behind_seconds() : 0) : 0;
    pthread_mutex_unlock(&held);
    return t < 0 ? 0 : (long)t;
}
static long music_length(void)
{
    pthread_mutex_lock(&held);
    long n = piece ? (long)(about.frames / about.samplerate) : 0;
    pthread_mutex_unlock(&held);
    return n;
}
static void music_go_to(long second)
{
    pthread_mutex_lock(&held);
    if (piece) {
        take_back();
        sf_count_t to = (sf_count_t)second * about.samplerate;
        given = sf_seek(piece, to < 0 ? 0 : to > about.frames ? about.frames : to, SEEK_SET);
    }
    pthread_mutex_unlock(&held);
}
static void music_level(long hundredths)
{
    pthread_mutex_lock(&held);
    gain = (double)hundredths / 100 * (double)hundredths / 100;     /* as ears have it */
    take_back();
    pthread_mutex_unlock(&held);
}

/* What a file says about itself, with a tab after each: title, artist, album, number,
   year and how many seconds. "" if it isn't music. */
static const char *music_tags(const char *name)
{
    static char said[2048];
    static const int which[] = {SF_STR_TITLE, SF_STR_ARTIST, SF_STR_ALBUM, SF_STR_TRACKNUMBER, SF_STR_DATE};
    SF_INFO what;
    SNDFILE *f = opened(name, &what);
    size_t at = 0;
    if (!f)
        return "";
    for (int i = 0; i < 5; i++) {
        const char *s = sf_get_string(f, which[i]);
        size_t from = at;
        for (; s && *s && at < from + 300; s++)
            said[at++] = (unsigned char)*s < 32 ? ' ' : *s;
        while (at > from && s && *s && ((unsigned char)said[at - 1] & 0xc0) == 0x80)
            at--;                       /* never half of a character */
        said[at++] = '\t';
    }
    snprintf(said + at, sizeof said - at, "%ld\t", (long)(what.frames / what.samplerate));
    sf_close(f);
    return said;
}

#endif
