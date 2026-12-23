/*
 * What the compositor needs in C, beside wlroots itself.
 *
 * wlroots tells of everything through a wl_signal, at the moment it happens and
 * often in the middle of something else. Here each one is written down instead,
 * and wc_next hands them to the LOGIC 66 side one at a time, in order.
 *
 * What a happening is about is always still there when it is handed over: when
 * something goes, what was waiting about it is dropped, and only a GONE is left.
 */
#ifndef MONDAS_WC_H
#define MONDAS_WC_H

#define WLR_USE_UNSTABLE
#include <stdlib.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/multi.h>
#include <wlr/backend/x11.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/util/log.h>
#include <xkbcommon/xkbcommon.h>

/* ---- What has happened ---- */

struct happening {
    struct wl_list link;
    int what;                   /* a position of HAPPENING                   */
    void *about;
    char text[64];              /* the name of a key                         */
};

static struct wl_list waiting = {&waiting, &waiting};
static struct happening current;        /* the one being dealt with          */

static struct happening *note(int what, void *about)
{
    struct happening *h = calloc(1, sizeof *h);
    if (!h) {
        l66_refuse("Memory. None left");
        return NULL;
    }
    h->what = what;
    h->about = about;
    wl_list_insert(waiting.prev, &h->link);
    return h;
}

/* ---- Ears: one for each thing listened to ---- */

struct ear {
    struct wl_listener heard, gone;
    int what;
    void *about;
};

static void ear_gone(struct wl_listener *l, void *data)
{
    struct ear *e = wl_container_of(l, e, gone);
    struct happening *h, *next;
    (void)data;

    wl_list_for_each_safe(h, next, &waiting, link)
        if (h->about == e->about && h->what != l66_HAPPENING_GONE) {
            wl_list_remove(&h->link);
            free(h);
        }
    /* Several ears may listen to one thing. It only goes once. */
    h = wl_list_empty(&waiting) ? NULL : wl_container_of(waiting.prev, h, link);
    if (!h || h->about != e->about)
        note(l66_HAPPENING_GONE, e->about);
    wl_list_remove(&e->heard.link);
    wl_list_remove(&e->gone.link);
    free(e);
}

static void listen_to(int what, void *about, struct wl_signal *signal, struct wl_signal *destroy,
                      wl_notify_func_t heard)
{
    struct ear *e = calloc(1, sizeof *e);
    if (!e) {
        l66_refuse("Memory. None left");
        return;
    }
    e->what = what;
    e->about = about;
    e->heard.notify = heard;
    e->gone.notify = ear_gone;
    wl_signal_add(signal, &e->heard);
    wl_signal_add(destroy, &e->gone);
}

/* Something happened to what we listen to. */
static void heard_plain(struct wl_listener *l, void *data)
{
    struct ear *e = wl_container_of(l, e, heard);
    (void)data;
    note(e->what, e->about);
}

/* Something new came: it is what the happening is about. */
static void heard_new(struct wl_listener *l, void *data)
{
    struct ear *e = wl_container_of(l, e, heard);
    note(e->what, data);
}

/* A new device. Only keyboards matter yet. */
static void heard_device(struct wl_listener *l, void *data)
{
    struct wlr_input_device *d = data;
    (void)l;
    if (d->type == WLR_INPUT_DEVICE_KEYBOARD)
        note(l66_HAPPENING_NEW_KEYBOARD, wlr_keyboard_from_input_device(d));
}

/* The window we are shown in was resized. That has to be answered on the spot. */
static void heard_size(struct wl_listener *l, void *data)
{
    struct wlr_output_event_request_state *asked = data;
    struct ear *e = wl_container_of(l, e, heard);
    if (wlr_output_commit_state(asked->output, asked->state))
        note(e->what, e->about);
}

static void heard_key(struct wl_listener *l, void *data)
{
    struct ear *e = wl_container_of(l, e, heard);
    struct wlr_keyboard *k = e->about;
    struct wlr_keyboard_key_event *key = data;
    const xkb_keysym_t *syms;

    if (key->state != WL_KEYBOARD_KEY_STATE_PRESSED || !k->xkb_state)
        return;
    int n = xkb_state_key_get_syms(k->xkb_state, key->keycode + 8, &syms);
    for (int i = 0; i < n; i++) {
        struct happening *h = note(l66_HAPPENING_KEY_DOWN, k);
        if (h && xkb_keysym_get_name(syms[i], h->text, sizeof h->text) < 0)
            strcpy(h->text, "?");
    }
}

static void listen_for_screens(struct wlr_backend *b)
{
    listen_to(l66_HAPPENING_NEW_SCREEN, b, &b->events.new_output, &b->events.destroy, heard_new);
}

static void listen_for_keyboards(struct wlr_backend *b)
{
    listen_to(l66_HAPPENING_NEW_KEYBOARD, b, &b->events.new_input, &b->events.destroy, heard_device);
}

static void listen_to_screen(struct wlr_output *s)
{
    listen_to(l66_HAPPENING_DRAW, s, &s->events.frame, &s->events.destroy, heard_plain);
    listen_to(l66_HAPPENING_RESIZED, s, &s->events.request_state, &s->events.destroy, heard_size);
}

static void listen_to_keyboard(struct wlr_keyboard *k)
{
    listen_to(l66_HAPPENING_KEY_DOWN, k, &k->events.key, &k->base.events.destroy, heard_key);
}

/* Wait until something happens, and give the first. Nothing at all is done in the
   meantime, so an idle screen costs nothing. */
static int wc_next(struct wl_display *display)
{
    struct wl_event_loop *loop = wl_display_get_event_loop(display);
    struct happening *h;

    if (wl_list_empty(&waiting)) {
        wl_display_flush_clients(display);
        if (wl_event_loop_dispatch(loop, -1) < 0) {
            l66_refuse("Events. Lost");
            return 0;
        }
        if (wl_list_empty(&waiting))
            return l66_HAPPENING_NOTHING;
    }
    h = wl_container_of(waiting.next, h, link);
    current = *h;
    wl_list_remove(&h->link);
    free(h);
    return current.what;
}

/* ---- Setting up ---- */

static void only_x11(struct wlr_backend *b, void *data)
{
    *(bool *)data |= wlr_backend_is_x11(b);
}

/* Is the compositor in a window on another desktop, rather than on the screen? */
static bool in_a_window(struct wlr_backend *b)
{
    bool x11 = false;
    if (wlr_backend_is_multi(b))
        wlr_multi_for_each_backend(b, only_x11, &x11);
    return x11;
}

static bool screen_begin(struct wlr_output *o, struct wlr_allocator *a, struct wlr_renderer *r)
{
    struct wlr_output_state s;
    if (!wlr_output_init_render(o, a, r))
        return false;
    wlr_output_state_init(&s);
    wlr_output_state_set_enabled(&s, true);
    struct wlr_output_mode *mode = wlr_output_preferred_mode(o);
    if (mode)
        wlr_output_state_set_mode(&s, mode);
    bool ok = wlr_output_commit_state(o, &s);
    wlr_output_state_finish(&s);
    return ok;
}

/* The layout comes from XKB_DEFAULT_LAYOUT until there is a setting for it. */
static bool keyboard_begin(struct wlr_keyboard *k)
{
    struct xkb_context *x = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_keymap *map = x ? xkb_keymap_new_from_names(x, NULL, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
    bool ok = map && wlr_keyboard_set_keymap(k, map);
    xkb_keymap_unref(map);
    xkb_context_unref(x);
    return ok;
}

static struct wlr_scene_rect *block_new(struct wlr_scene *s, int wide, int high, long colour)
{
    return wlr_scene_rect_create(&s->tree, wide, high, (float[4]){
        (float)(colour >> 16 & 255) / 255.0f, (float)(colour >> 8 & 255) / 255.0f,
        (float)(colour & 255) / 255.0f, 1.0f});
}

#endif
