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
#include <crypt.h>
#include <dbus/dbus.h>
#include <errno.h>
#include <libinput.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <virtgpu_drm.h>
#include <xcb/xcb.h>
#include <xf86drm.h>
#include <wlr/backend.h>
#include <wlr/backend/drm.h>
#include <wlr/backend/libinput.h>
#include <wlr/backend/multi.h>
#include <wlr/backend/session.h>
#include <wlr/backend/wayland.h>
#include <wlr/backend/x11.h>
#include <wlr/interfaces/wlr_keyboard.h>
#include <wlr/render/allocator.h>
#include <wlr/render/pixman.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_pointer_gestures_v1.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_switch.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/config.h>
#if WLR_HAS_XWAYLAND
#include <wlr/xwayland.h>
#endif
#include <xkbcommon/xkbcommon.h>

#include "lettering.h"

static struct wlr_session *session;     /* our hold on the console, if we are on one */

/* ---- What has happened ---- */

struct happening {
    struct wl_list link;
    int what;                   /* a position of HAPPENING                   */
    void *about;
    char text[64];              /* the name of a key                         */
    char typed[16];             /* and what it writes                        */
    char words[400];            /* a notice                                  */
    long number;                /* which control, or how many columns        */
    int x, y;                   /* where the pointer was                     */
    struct wlr_keyboard_key_event key;
    struct wlr_keyboard_modifiers held;     /* the modifiers at that moment  */
    uint32_t mods;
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

static void awake(void);                /* somebody is there: see daily.h    */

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

/* The window we are shown in was resized. That has to be answered on the spot. */
static void heard_size(struct wl_listener *l, void *data)
{
    struct wlr_output_event_request_state *asked = data;
    struct ear *e = wl_container_of(l, e, heard);
    if (wlr_output_commit_state(asked->output, asked->state))
        note(e->what, e->about);
}

/* Every key is written down, going down and coming up. What it is for is decided
   on the LOGIC 66 side, which passes on those it doesn't want. It is named as it
   is without Shift, so that Shift can be told apart. */
static void heard_key(struct wl_listener *l, void *data)
{
    struct ear *e = wl_container_of(l, e, heard);
    struct wlr_keyboard *k = e->about;
    struct wlr_keyboard_key_event *key = data;
    awake();
    struct happening *h = note(e->what, k);
    const xkb_keysym_t *syms;

    if (!h)
        return;
    h->key = *key;
    h->mods = wlr_keyboard_get_modifiers(k);
    strcpy(h->text, "?");
    if (k->xkb_state) {
        uint32_t code = key->keycode + 8;
        if (xkb_state_key_get_utf8(k->xkb_state, code, h->typed, sizeof h->typed) < 1 || (unsigned char)*h->typed < 32
            || *h->typed == 127)
            *h->typed = 0;
        /* By the first layout, so that orders are on the same keys in every language. */
        if (xkb_keymap_key_get_syms_by_level(k->keymap, code, 0, 0, &syms) > 0)
            xkb_keysym_get_name(syms[0], h->text, sizeof h->text);
    }
}

static void heard_modifiers(struct wl_listener *l, void *data)
{
    struct ear *e = wl_container_of(l, e, heard);
    struct happening *h = note(e->what, e->about);
    (void)data;
    if (h) {
        h->held = ((struct wlr_keyboard *)e->about)->modifiers;
        h->mods = wlr_keyboard_get_modifiers(e->about);
    }
}

static void listen_for_screens(struct wlr_backend *b)
{
    listen_to(l66_HAPPENING_NEW_SCREEN, b, &b->events.new_output, &b->events.destroy, heard_new);
}

static void listen_to_screen(struct wlr_output *s)
{
    listen_to(l66_HAPPENING_DRAW, s, &s->events.frame, &s->events.destroy, heard_plain);
    listen_to(l66_HAPPENING_RESIZED, s, &s->events.request_state, &s->events.destroy, heard_size);
}

static void listen_to_keyboard(struct wlr_keyboard *k)
{
    listen_to(l66_HAPPENING_KEY, k, &k->events.key, &k->base.events.destroy, heard_key);
    listen_to(l66_HAPPENING_MODIFIERS, k, &k->events.modifiers, &k->base.events.destroy, heard_modifiers);
}

/* Wait until something happens, and give the first. Nothing at all is done in the
   meantime, so an idle screen costs nothing. */
static int wc_next(struct wl_display *display)
{
    struct wl_event_loop *loop = wl_display_get_event_loop(display);
    struct happening *h;

    /* What was put off until there was time, such as drawing the last change, may itself
       be something that happens. Do it before looking, because dispatch would do it and
       then go on to wait, with that still unheard. */
    if (wl_list_empty(&waiting))
        wl_event_loop_dispatch_idle(loop);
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

static struct wlr_output_layout *layout;

/* Back from another console: draw every screen again. */
static void console_changed(struct wl_listener *l, void *data)
{
    struct wlr_output_layout_output *o;
    (void)l;
    (void)data;
    if (session->active && layout)
        wl_list_for_each(o, &layout->outputs, link)
            o->output->needs_frame = true;      /* wlroots has begun one already */
}

static struct wlr_backend *backend_new(struct wl_display *d)
{
    static struct wl_listener changed = {.notify = console_changed};
    struct wlr_backend *b = wlr_backend_autocreate(wl_display_get_event_loop(d), &session);
    if (b && session)
        wl_signal_add(&session->events.active, &changed);
    return b;
}

static void only_x11(struct wlr_backend *b, void *data)
{
    *(bool *)data |= wlr_backend_is_x11(b) || wlr_backend_is_wl(b);
}

/* Is the compositor in a window on another desktop, rather than on the screen? */
static bool in_a_window(struct wlr_backend *b)
{
    bool x11 = false;
    if (wlr_backend_is_multi(b))
        wlr_multi_for_each_backend(b, only_x11, &x11);
    return x11;
}

static xcb_atom_t atom(xcb_connection_t *x, const char *name)
{
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(x, xcb_intern_atom(x, 0, (uint16_t)strlen(name), name), NULL);
    xcb_atom_t a = r ? r->atom : XCB_ATOM_NONE;
    free(r);
    return a;
}

/* On another desktop, ask it not to put a bar and buttons of its own round our
   window. wlroots has no way to say this, so it is said directly: the window is the
   one with our title. This is tried until the desktop knows of the window, for up
   to three seconds. */
static struct wl_event_source *bare_timer;
static int bare_tries;

static int bare_window(void *data)
{
    xcb_connection_t *x = data;
    xcb_window_t root = xcb_setup_roots_iterator(xcb_get_setup(x)).data->root;
    xcb_atom_t hints = atom(x, "_MOTIF_WM_HINTS"), name = atom(x, "_NET_WM_NAME");
    xcb_get_property_reply_t *all = xcb_get_property_reply(x,
        xcb_get_property(x, 0, root, atom(x, "_NET_CLIENT_LIST"), XCB_ATOM_WINDOW, 0, 4096), NULL);
    bool found = false;

    for (int i = 0; all && i < xcb_get_property_value_length(all) / 4; i++) {
        xcb_window_t w = ((xcb_window_t *)xcb_get_property_value(all))[i];
        xcb_get_property_reply_t *r = xcb_get_property_reply(x,
            xcb_get_property(x, 0, w, name, XCB_ATOM_ANY, 0, 64), NULL);
        if (r && xcb_get_property_value_length(r) == 9 && !memcmp(xcb_get_property_value(r), "MONDAS WC", 9)) {
            const uint32_t none[5] = {2, 0, 0, 0, 0};       /* only the decorations are meant: none */
            xcb_change_property(x, XCB_PROP_MODE_REPLACE, w, hints, hints, 32, 5, none);
            found = true;
        }
        free(r);
    }
    free(all);
    xcb_flush(x);
    if (!found && ++bare_tries < 60) {
        wl_event_source_timer_update(bare_timer, 50);
        return 0;
    }
    xcb_get_input_focus_reply_t *done = xcb_get_input_focus_reply(x, xcb_get_input_focus(x), NULL);
    free(done);                                             /* it has all arrived */
    xcb_disconnect(x);
    return 0;
}

static void screen_title(struct wlr_output *o, const char *title)
{
    if (wlr_output_is_x11(o)) {
        wlr_x11_output_set_title(o, title);
        xcb_connection_t *x = bare_timer ? NULL : xcb_connect(NULL, NULL);
        if (x && !xcb_connection_has_error(x)) {
            bare_timer = wl_event_loop_add_timer(o->event_loop, bare_window, x);
            wl_event_source_timer_update(bare_timer, 1);
        }
    }
    else if (wlr_output_is_wl(o))
        wlr_wl_output_set_title(o, title);
}

/* How much to enlarge everything, in hundredths. An ordinary screen has about 100
   dots to the inch, and is left alone. The finest are twice that and more. */
static long natural_scale(struct wlr_output *o)
{
    struct wlr_output_mode *mode = wlr_output_preferred_mode(o);
    if (!mode || o->phys_width < 100)
        return 100;
    double inch = mode->width / (o->phys_width / 25.4), quarters = (double)(long)(inch / 170 * 4 + 0.5);
    return quarters < 4 ? 100 : quarters > 12 ? 300 : (long)quarters * 25;
}

static int logical(struct wlr_output *o, bool wide)
{
    int w, h;
    wlr_output_effective_resolution(o, &w, &h);
    return wide ? w : h;
}

/* The size that whatever started the machine asked for, if it did: the kernel was
   given mondas.screen=1440x960. A virtual machine needs this, because the size its
   screen has at first is that of a window nobody has made larger yet. */
static bool size_asked(int *wide, int *high)
{
    char line[4096];
    FILE *f = fopen("/proc/cmdline", "r");
    size_t n = f ? fread(line, 1, sizeof line - 1, f) : 0;
    if (f)
        fclose(f);
    line[n] = 0;
    const char *at = strstr(line, "mondas.screen=");
    return at && sscanf(at, "mondas.screen=%5dx%5d", wide, high) == 2 && *wide >= 320 && *high >= 200;
}

/* Set that size, from the sizes the screen knows or as one of our own. */
static bool set_size_asked(struct wlr_output *o, struct wlr_output_state *s)
{
    int wide, high;
    struct wlr_output_mode *m, *found = NULL;
    if (!wlr_output_is_drm(o) || !size_asked(&wide, &high))
        return false;
    wl_list_for_each(m, &o->modes, link)
        if (m->width == wide && m->height == high)
            found = m;
    if (found)
        wlr_output_state_set_mode(s, found);
    else
        wlr_output_state_set_custom_mode(s, wide, high, 0);
    return wlr_output_test_state(o, s);
}

static bool screen_begin(struct wlr_output *o, struct wlr_allocator *a, struct wlr_renderer *r, long hundredths)
{
    struct wlr_output_state s;
    if (!wlr_output_init_render(o, a, r))
        return false;
    wlr_output_state_init(&s);
    wlr_output_state_set_enabled(&s, true);
    wlr_output_state_set_scale(&s, (float)hundredths / 100.0f);
    struct wlr_output_mode *mode = wlr_output_preferred_mode(o);
    if (!set_size_asked(o, &s) && mode)
        wlr_output_state_set_mode(&s, mode);
    bool ok = wlr_output_commit_state(o, &s);
    wlr_output_state_finish(&s);
    return ok;
}

/* What is written on the keys, kept for the next keyboard, as it is the same on all. */
static struct xkb_keymap *usual_keys;
static char usual_layout[200];

static bool keyboard_begin(struct wlr_keyboard *k, const char *layout)
{
    if (!usual_keys || strcmp(layout, usual_layout)) {
        struct xkb_context *x = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
        struct xkb_rule_names names = {.layout = layout};
        xkb_keymap_unref(usual_keys);
        usual_keys = x ? xkb_keymap_new_from_names(x, &names, XKB_KEYMAP_COMPILE_NO_FLAGS) : NULL;
        snprintf(usual_layout, sizeof usual_layout, "%s", layout);
        xkb_context_unref(x);
    }
    wlr_keyboard_set_repeat_info(k, 25, 600);
    return usual_keys && wlr_keyboard_set_keymap(k, usual_keys);
}

/* A virtual machine can have a card that only shows pictures. Its driver would then
   draw everything on the processor, and more slowly than we do. */
static bool only_shows(int card)
{
    drmVersion *v = card >= 0 ? drmGetVersion(card) : NULL;
    bool plain = false;
    if (v && !strcmp(v->name, "virtio_gpu")) {
        int can = 0;
        struct drm_virtgpu_getparam ask = {.param = VIRTGPU_PARAM_3D_FEATURES, .value = (uint64_t)(uintptr_t)&can};
        plain = drmIoctl(card, DRM_IOCTL_VIRTGPU_GETPARAM, &ask) || !can;
    }
    drmFreeVersion(v);
    return plain;
}

static struct wlr_renderer *renderer_new(struct wlr_backend *b)
{
    if (only_shows(wlr_backend_get_drm_fd(b)))
        setenv("WLR_RENDERER", "pixman", 0);
    struct wlr_renderer *r = wlr_renderer_autocreate(b);
    if (!r) {
        setenv("WLR_RENDERER", "pixman", 1);
        r = wlr_renderer_autocreate(b);
    }
    return r;
}

static const char *drawn_by(struct wlr_renderer *r)
{
    return wlr_renderer_is_pixman(r) ? "The processor" : "The graphics card";
}

static void colour_of(long colour, float to[4])
{
    to[0] = (float)(colour >> 16 & 255) / 255.0f;
    to[1] = (float)(colour >> 8 & 255) / 255.0f;
    to[2] = (float)(colour & 255) / 255.0f;
    to[3] = 1.0f;
}

static struct wlr_scene_rect *block_new(struct wlr_scene *s, long colour)
{
    float c[4];
    colour_of(colour, c);
    return wlr_scene_rect_create(&s->tree, 0, 0, c);
}

static void block_put(struct wlr_scene_rect *b, int x, int y, int wide, int high)
{
    wlr_scene_node_set_position(&b->node, x, y);
    wlr_scene_rect_set_size(b, wide > 0 ? wide : 0, high > 0 ? high : 0);
}

/* In front of everything, windows too. */
static void block_raise(struct wlr_scene_rect *b) { wlr_scene_node_raise_to_top(&b->node); }

/* Draw what has changed, and tell programs that they may draw again. */
static bool show(struct wlr_scene_output *v)
{
    struct timespec now;
    if (session && !session->active)            /* another console is showing */
        return true;
    bool ok = wlr_scene_output_commit(v, NULL);
    clock_gettime(CLOCK_MONOTONIC, &now);
    wlr_scene_output_send_frame_done(v, &now);
    return ok;
}

/* ---- What programs are offered ---- */

static struct wlr_scene *scene;
/* Every window, menu and tip is in here, so that all can be put away at once. What
   is put away can't be seen, clicked or typed in. */
static struct wlr_scene_tree *programs;
static struct wlr_seat *seat;
static struct wlr_cursor *cursor;
static struct wlr_xcursor_manager *pointers;
static bool passed[KEY_CNT];                    /* keys the program knows of  */

enum { CONTROLS = 3 };

/* A window. It is ours, so it is still here after the program's part has gone:
   `top` is NULL then, and `x` too. It has one or the other: `x` is for a program
   that uses X11. */
struct window {
    struct wl_list link;                        /* in `windows`               */
    long id;
    struct wlr_xdg_toplevel *top;
    struct wlr_xwayland_surface *x;
    struct wlr_scene_tree *tree, *inside, *popups;
    struct wlr_scene_rect *fill, *edge[4];      /* above, below, left, right  */
    struct label *name, *control[CONTROLS];
    int wide, high, above;                      /* the inside, and the room
                                                   above it for the name      */
    struct wlr_box all;                         /* where it is, edges included */
    bool is_open, floats, asked_less, whole;
    struct window *over;                        /* what a dialog is in front of */
    struct wl_listener opened, closed, commit, gone, maximize, fullscreen, title, app;
    struct wl_listener linked, unlinked, configure, activate;   /* for `x`   */
};

static struct wl_list windows = {&windows, &windows};
static struct { struct window *w; long n; } pointed;    /* the control under the pointer */

enum { EDGE = 2 };

#if !WLR_HAS_XWAYLAND
/* So that the rest needn't ask: without X11, `x` is always NULL. */
struct wlr_xwayland_surface {
    struct wlr_surface *surface;
    struct wlr_xwayland_surface *parent;
    char *title, *class;
    int width, height;
};
#define wlr_xwayland_surface_configure(...) ((void)0)
#define wlr_xwayland_surface_activate(...) ((void)0)
#define wlr_xwayland_surface_restack(...) ((void)0)
#define wlr_xwayland_surface_close(...) ((void)0)
#define wlr_xwayland_surface_set_fullscreen(...) ((void)0)
#endif

/* Is there still a program behind it, that can be told things? */
static bool window_hears(struct window *w)
{
    return w->x || (w->top && w->top->base->initialized);
}

/* What the program has drawn: the part of its picture that is the window. */
static struct wlr_box window_drawn(struct window *w)
{
    if (w->top)
        return w->top->base->current.geometry;
    return w->x ? (struct wlr_box){0, 0, w->x->width, w->x->height} : (struct wlr_box){0};
}

static struct wlr_surface *window_surface(struct window *w)
{
    return w->top ? w->top->base->surface : w->x ? w->x->surface : NULL;
}

/* Tell the program how big to be, and, for X11, where it is. 0 lets it choose. */
static void window_size(struct window *w, int x, int y, int wide, int high)
{
    if (w->top) {
        wlr_xdg_toplevel_set_size(w->top, wide, high);
    } else if (w->x) {
        wlr_xwayland_surface_configure(w->x, (int16_t)x, (int16_t)y,
                                       (uint16_t)(wide ? wide : w->x->width), (uint16_t)(high ? high : w->x->height));
    }
}

/* Put a window's edges and everything inside them in their places. */
static void window_frame(struct window *w, int x, int y, int wide, int high)
{
    const int EDGE_NOW = w->whole ? 0 : EDGE;
    w->all = (struct wlr_box){x, y, wide, high};
    wlr_scene_node_set_position(&w->tree->node, x, y);
    block_put(w->fill, 0, 0, wide, high);
    block_put(w->edge[0], 0, 0, wide, EDGE_NOW);
    block_put(w->edge[1], 0, high - EDGE_NOW, wide, EDGE_NOW);
    block_put(w->edge[2], 0, 0, EDGE_NOW, high);
    block_put(w->edge[3], wide - EDGE_NOW, 0, EDGE_NOW, high);
    if (w->name)
        wlr_scene_node_set_enabled(&w->name->shown->node, w->above > 0);
    for (int i = 0; i < CONTROLS; i++)
        if (w->control[i])
            wlr_scene_node_set_enabled(&w->control[i]->shown->node, w->above > 0);
    /* A program that won't fill the room it has is put in the middle of it. */
    struct wlr_box g = window_drawn(w);
    int right = !w->floats && g.width > 0 && g.width < w->wide ? (w->wide - g.width) / 2 : 0;
    int down = !w->floats && g.height > 0 && g.height < w->high ? (w->high - g.height) / 2 : 0;
    if (w->inside)
        wlr_scene_node_set_position(&w->inside->node, EDGE_NOW + right, EDGE_NOW + w->above + down);
    wlr_scene_node_set_position(&w->popups->node, EDGE_NOW + right, EDGE_NOW + w->above + down);
}

/* A dialog is as big as its program wants, in the middle of what it is over. */
static void window_float(struct window *w)
{
    struct wlr_box drawn = window_drawn(w), *g = &drawn, room, in;
    int wide = g->width + 2 * EDGE, high = g->height + 2 * EDGE + w->above;

    wlr_output_layout_get_box(layout, wlr_output_layout_output_at(layout, 1, 1), &room);
    /* One that wants nearly the whole screen is asked, once, to take less. */
    int most_wide = room.width * 3 / 4, most_high = room.height * 3 / 4;
    if (w->is_open && !w->asked_less && (g->width > most_wide || g->height > most_high)) {
        w->asked_less = true;
        window_size(w, 0, 0, g->width < most_wide ? g->width : most_wide,
                    g->height < most_high ? g->height : most_high);
    }
    in = w->over && w->over->all.width > 0 ? w->over->all : room;
    int x = in.x + (in.width - wide) / 2, y = in.y + (in.height - high) / 2;
    if (x + wide > room.width)
        x = room.width - wide;
    if (y + high > room.height)
        y = room.height - high;
    x = x > 0 ? x : 0;
    y = y > 0 ? y : 0;
    window_frame(w, x, y, wide, high);
    /* X11 programs work out where their menus go from where they think they are. */
    if (w->x)
        window_size(w, x + EDGE, y + EDGE + w->above, g->width, g->height);
}

/* The program may be slow to take its size, or not want it. Never show more of it
   than there is room for. */
static void window_fit(struct window *w)
{
    struct wlr_box g = window_drawn(w);
    if (!w->inside)
        return;
    if (w->floats) {
        window_float(w);
    } else if (w->wide > 0 && w->high > 0 && !wl_list_empty(&w->inside->children)) {
        wlr_scene_subsurface_tree_set_clip(&w->inside->node, &(struct wlr_box){g.x, g.y, w->wide, w->high});
        window_frame(w, w->all.x, w->all.y, w->all.width, w->all.height);
    }
}

static void window_opened(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, opened);
    (void)data;
    w->is_open = true;
    note(l66_HAPPENING_OPENED, w);
}

static void window_closed(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, closed);
    (void)data;
    w->is_open = false;
    note(l66_HAPPENING_CLOSED, w);
}

static void window_commit(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, commit);
    (void)data;
    if (w->top->base->initial_commit)           /* it is asking for its size  */
        note(l66_HAPPENING_ASKING, w);
    else
        window_fit(w);
}

/* It wants the whole screen, or not to have it any more. */
static bool wants_whole(struct window *w)
{
#if WLR_HAS_XWAYLAND
    if (w->x)
        return w->x->fullscreen;
#endif
    return w->top && w->top->requested.fullscreen;
}

/* It may not choose its own size, but it has to be answered. */
static void window_maximize(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, maximize);
    (void)data;
    if (w->top->base->initialized)
        wlr_xdg_surface_schedule_configure(w->top->base);
}

static void window_fullscreen(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, fullscreen);
    (void)data;
    if (window_hears(w))
        note(l66_HAPPENING_WHOLE_ASKED, w);
    if (w->top && w->top->base->initialized)
        wlr_xdg_surface_schedule_configure(w->top->base);
}

static void window_gone(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, gone);
    (void)data;
    w->top = NULL;
    w->is_open = false;
    w->inside = NULL;                           /* wlroots clears that away   */
    wl_list_remove(&w->opened.link);
    wl_list_remove(&w->closed.link);
    wl_list_remove(&w->commit.link);
    wl_list_remove(&w->gone.link);
    wl_list_remove(&w->maximize.link);
    wl_list_remove(&w->fullscreen.link);
    wl_list_remove(&w->title.link);
    wl_list_remove(&w->app.link);
    note(l66_HAPPENING_WINDOW_GONE, w);
}

static void window_title(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, title);
    (void)data;
    note(l66_HAPPENING_RENAMED, w);
}

static void window_app(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, app);
    (void)data;
    note(l66_HAPPENING_RENAMED, w);
}

/* What is the same for every window, whatever its program speaks. */
static struct window *window_new(void)
{
    static long last;
    struct window *w = calloc(1, sizeof *w);
    if (!w)
        return NULL;
    w->id = ++last;
    w->tree = wlr_scene_tree_create(programs);
    w->tree->node.data = w;
    wl_list_insert(&windows, &w->link);
    w->fill = wlr_scene_rect_create(w->tree, 0, 0, (float[4]){0, 0, 0, 1});
    for (int i = 0; i < 4; i++)
        w->edge[i] = wlr_scene_rect_create(w->tree, 0, 0, (float[4]){0, 0, 0, 1});
    wlr_scene_node_set_enabled(&w->tree->node, false);
    return w;
}

static void new_window(struct wl_listener *l, void *data)
{
    struct wlr_xdg_toplevel *top = data;
    struct window *w = window_new();
    (void)l;

    if (!w) {
        wl_resource_post_no_memory(top->resource);
        return;
    }
    w->top = top;
    w->inside = wlr_scene_xdg_surface_create(w->tree, top->base);
    w->popups = wlr_scene_tree_create(w->tree);
    top->base->data = w->popups;                /* where its menus go         */
#define HEAR(ear, does, signal) (w->ear.notify = does, wl_signal_add(&(signal), &w->ear))
    HEAR(opened, window_opened, top->base->surface->events.map);
    HEAR(closed, window_closed, top->base->surface->events.unmap);
    HEAR(commit, window_commit, top->base->surface->events.commit);
    HEAR(gone, window_gone, top->events.destroy);
    HEAR(maximize, window_maximize, top->events.request_maximize);
    HEAR(fullscreen, window_fullscreen, top->events.request_fullscreen);
    HEAR(title, window_title, top->events.set_title);
    HEAR(app, window_app, top->events.set_app_id);
#undef HEAR
    note(l66_HAPPENING_NEW_WINDOW, w);
}

/* Show a window here, edges included, and tell its program the size. */
static void window_put(struct window *w, int x, int y, int wide, int high, int above)
{
    const int edge = w->whole ? 0 : EDGE;
    int in_wide = wide > 2 * edge ? wide - 2 * edge : 1;
    int in_high = high > 2 * edge + above ? high - 2 * edge - above : 1;

    if (!window_hears(w))
        return;
    wlr_scene_node_set_enabled(&w->tree->node, true);
    w->floats = false;
    w->above = above;
    bool same = w->wide == in_wide && w->high == in_high && w->all.x == x && w->all.y == y;
    w->wide = in_wide;
    w->high = in_high;
    window_frame(w, x, y, wide, high);
    if (!same || (w->top && !w->top->base->configured)) {
        window_size(w, x + edge, y + edge + above, in_wide, in_high);
        if (w->top) {
            /* Some programs keep to the size they are given only if it is called
               maximized. */
            wlr_xdg_toplevel_set_tiled(w->top, WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT);
            wlr_xdg_toplevel_set_maximized(w->top, true);
        }
    }
    window_fit(w);
}

/* Whether a window has the whole screen. Its place is given with window_put. */
static void window_whole(struct window *w, bool whole)
{
    if (w->whole == whole || !window_hears(w))
        return;
    w->whole = whole;
    w->wide = 0;                                /* so that it is told its size */
    if (w->top)
        wlr_xdg_toplevel_set_fullscreen(w->top, whole);
    else
        wlr_xwayland_surface_set_fullscreen(w->x, whole);
}

/* The least width a program can use, or 0 if it doesn't say. */
static long window_least(struct window *w)
{
#if WLR_HAS_XWAYLAND
    if (w->x)
        return w->x->size_hints && w->x->size_hints->flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE
            ? w->x->size_hints->min_width : 0;
#endif
    return w->top ? w->top->current.min_width : 0;
}

/* Show a dialog over another window, at the size its program wants. */
static void window_over(struct window *w, struct window *over, int above)
{
    if (!window_hears(w))
        return;
    w->floats = true;
    w->over = over == w ? NULL : over;
    w->above = above;
    wlr_scene_node_set_enabled(&w->tree->node, w->is_open);
    if (w->top && !w->top->base->configured)
        wlr_xdg_toplevel_set_size(w->top, 0, 0);
    window_float(w);
    wlr_scene_node_raise_to_top(&w->tree->node);
}

/* The window that a dialog belongs to. */
static long parent_id(struct window *w)
{
    struct window *p;
    if ((w->top && w->top->parent) || (w->x && w->x->parent))
        wl_list_for_each(p, &windows, link)
            if (w->top ? p->top == w->top->parent : p->x == w->x->parent)
                return p->id;
    return 0;
}

static const char *window_name(struct window *w)
{
    const char *n = w->top ? w->top->title : w->x ? w->x->title : NULL;
    if (!n || !*n)
        n = w->top ? w->top->app_id : w->x ? w->x->class : NULL;
    return clean(n && *n ? n : "Untitled");
}

static struct label *window_label(struct window *w, long size)
{
    if (!w->name)
        w->name = label_new(w->tree, size);
    return w->name;
}

/* The glyphs beside a window's name, from 1, that something can be done with. */
static struct label *window_control(struct window *w, long n, long size)
{
    if (n < 1 || n > CONTROLS)
        return NULL;
    if (!w->control[n - 1])
        w->control[n - 1] = label_new(w->tree, size);
    return w->control[n - 1];
}

static void window_close(struct window *w)
{
    if (w->top)
        wlr_xdg_toplevel_send_close(w->top);
    else if (w->x)
        wlr_xwayland_surface_close(w->x);
}

static void window_hide(struct window *w)
{
    wlr_scene_node_set_enabled(&w->tree->node, false);
    /* It still has to be told a size once, or it would wait for ever. */
    if (w->top && w->top->base->initialized && !w->top->base->configured)
        wlr_xdg_surface_schedule_configure(w->top->base);
}

static void window_colour(struct window *w, long colour, long fill)
{
    float c[4];
    colour_of(fill, c);
    wlr_scene_rect_set_color(w->fill, c);
    colour_of(colour, c);
    for (int i = 0; i < 4; i++)
        wlr_scene_rect_set_color(w->edge[i], c);
}

static void window_end(struct window *w)
{
    struct window *other;
    wl_list_for_each(other, &windows, link)
        if (other->over == w)
            other->over = NULL;
    if (pointed.w == w)
        pointed.w = NULL;
    struct happening *h, *next;                 /* nothing more can happen to it */
    wl_list_for_each_safe(h, next, &waiting, link)
        if (h->about == w) {
            wl_list_remove(&h->link);
            free(h);
        }
    wl_list_remove(&w->link);
    wlr_scene_node_destroy(&w->tree->node);
    for (int i = -1; i < CONTROLS; i++) {
        struct label *l = i < 0 ? w->name : w->control[i];
        if (l)
            free(l->words);
        free(l);
    }
    free(w);
}

/* ---- Menus: they belong to a window, and only wlroots needs to know ---- */

struct popup {
    struct wlr_xdg_popup *popup;
    struct wl_listener commit, gone;
};

static void popup_commit(struct wl_listener *l, void *data)
{
    struct popup *p = wl_container_of(l, p, commit);
    (void)data;
    if (!p->popup->base->initial_commit)
        return;
    /* Keep it on the screen that its window is on. */
    struct wlr_scene_tree *at = p->popup->base->data;
    struct wlr_box room;
    int x, y;
    while (at->node.parent && at->node.parent != programs && at->node.parent->node.parent != programs)
        at = at->node.parent;
    wlr_scene_node_coords(&at->node, &x, &y);
    wlr_output_layout_get_box(layout, wlr_output_layout_output_at(layout, x, y), &room);
    room.x -= x;
    room.y -= y;
    if (room.width > 0)
        wlr_xdg_popup_unconstrain_from_box(p->popup, &room);
    wlr_xdg_surface_schedule_configure(p->popup->base);
}

static void popup_gone(struct wl_listener *l, void *data)
{
    struct popup *p = wl_container_of(l, p, gone);
    (void)data;
    wl_list_remove(&p->commit.link);
    wl_list_remove(&p->gone.link);
    free(p);
}

static void new_popup(struct wl_listener *l, void *data)
{
    struct wlr_xdg_popup *popup = data;
    struct wlr_xdg_surface *parent = popup->parent ? wlr_xdg_surface_try_from_wlr_surface(popup->parent) : NULL;
    struct popup *p = calloc(1, sizeof *p);
    (void)l;

    if (!p || !parent || !parent->data) {
        free(p);
        wlr_xdg_popup_destroy(popup);
        return;
    }
    p->popup = popup;
    popup->base->data = wlr_scene_xdg_surface_create(parent->data, popup->base);
    p->commit.notify = popup_commit;
    wl_signal_add(&popup->base->surface->events.commit, &p->commit);
    p->gone.notify = popup_gone;
    wl_signal_add(&popup->events.destroy, &p->gone);
}

/* We draw the edges, so programs shouldn't. */
struct trim { struct wlr_xdg_toplevel_decoration_v1 *d; struct wl_listener commit, mode, gone; };

static void trim_set(struct trim *t)
{
    if (t->d->toplevel->base->initialized)
        wlr_xdg_toplevel_decoration_v1_set_mode(t->d, WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

static void trim_commit(struct wl_listener *l, void *data)
{
    struct trim *t = wl_container_of(l, t, commit);
    (void)data;
    if (t->d->toplevel->base->initial_commit)
        trim_set(t);
}

static void trim_mode(struct wl_listener *l, void *data)
{
    struct trim *t = wl_container_of(l, t, mode);
    (void)data;
    trim_set(t);
}

static void trim_gone(struct wl_listener *l, void *data)
{
    struct trim *t = wl_container_of(l, t, gone);
    (void)data;
    wl_list_remove(&t->commit.link);
    wl_list_remove(&t->mode.link);
    wl_list_remove(&t->gone.link);
    free(t);
}

static void new_trim(struct wl_listener *l, void *data)
{
    struct trim *t = calloc(1, sizeof *t);
    (void)l;
    if (!t)
        return;
    t->d = data;
    t->commit.notify = trim_commit;
    wl_signal_add(&t->d->toplevel->base->surface->events.commit, &t->commit);
    t->mode.notify = trim_mode;
    wl_signal_add(&t->d->events.request_mode, &t->mode);
    t->gone.notify = trim_gone;
    wl_signal_add(&t->d->events.destroy, &t->gone);
}

static uint32_t milliseconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* ---- The order key ----

   Tapped by itself, it is for us. Held while something else is pressed, it is for the
   program. Which it is can't be known when it goes down, so it is held back until then. */

static struct {
    bool waits;
    struct wlr_keyboard_key_event key;
} tap;

static void hold_key(void)
{
    wlr_seat_set_keyboard(seat, current.about);
    tap.waits = true;
    tap.key = current.key;
}

/* It has come up again. Was it by itself all that time? */
static bool was_tapped(void)
{
    bool was = tap.waits;
    tap.waits = false;
    return was;
}

/* Nothing is held any more, as far as programs are concerned, but Caps Lock stays. */
static void keys_let_go(void)
{
    struct wlr_keyboard *k = seat ? wlr_seat_get_keyboard(seat) : NULL;
    if (!k)
        return;
    tap.waits = false;
    wlr_seat_keyboard_notify_modifiers(seat, &(struct wlr_keyboard_modifiers){
        .locked = k->modifiers.locked, .group = k->modifiers.group});
}

/* Show another console, as Ctrl-Alt-F1 and so on do. Those will be let go where we can't
   see it. */
static bool switch_console(long n)
{
    if (session)
        keys_let_go();
    return session && n > 0 && n < 64 && wlr_session_change_vt(session, (unsigned)n);
}

/* It wasn't: tell the program after all. */
static void pass_held(void)
{
    struct wlr_keyboard *k = wlr_seat_get_keyboard(seat);
    if (!tap.waits)
        return;
    tap.waits = false;
    if (!k || tap.key.keycode >= KEY_CNT)
        return;
    passed[tap.key.keycode] = true;
    wlr_seat_keyboard_notify_key(seat, tap.key.time_msec, tap.key.keycode, WL_KEYBOARD_KEY_STATE_PRESSED);
    wlr_seat_keyboard_notify_modifiers(seat, &k->modifiers);
}

#include "daily.h"

/* ---- The pointer ---- */

/* A button is down on a window's name, or on a part of the screen that is being chosen.
   Until it comes up, the pointer is for us. */
static struct {
    bool now, wanted;
} grip;

/* Have the next button that goes down choose a part of the screen, or not. */
static void choose_part(bool wanted) { grip.wanted = wanted; }

static struct happening *note_pointer(int what, struct window *w)
{
    struct happening *h = note(what, w);
    if (h) {
        h->x = (int)cursor->x;
        h->y = (int)cursor->y;
    }
    return h;
}

/* Where it has got to. A mouse can move a thousand times a second, so one that hasn't
   been dealt with yet is brought up to date. */
static bool gripping(void)
{
    if (!grip.now)
        return false;
    struct happening *h = wl_list_empty(&waiting) ? NULL : wl_container_of(waiting.prev, h, link);
    if (h && h->what == l66_HAPPENING_DRAGGED) {
        h->x = (int)cursor->x;
        h->y = (int)cursor->y;
    } else {
        note_pointer(l66_HAPPENING_DRAGGED, NULL);
    }
    return true;
}

/* The surface under the pointer, and the window it is part of. */
static struct wlr_surface *under(double *x, double *y, struct window **w)
{
    struct wlr_scene_node *n = wlr_scene_node_at(&programs->node, cursor->x, cursor->y, x, y);
    struct wlr_scene_surface *s = n && n->type == WLR_SCENE_NODE_BUFFER
        ? wlr_scene_surface_try_from_buffer(wlr_scene_buffer_from_node(n)) : NULL;
    *w = NULL;
    for (struct wlr_scene_tree *t = n ? n->parent : NULL; t && !*w; t = t->node.parent)
        *w = t->node.data;
    return s ? s->surface : NULL;
}

/* The control under the pointer, from 1, and its window. 0 if there is none. */
static long control_under(struct window **w)
{
    double x, y;
    struct wlr_scene_node *n = wlr_scene_node_at(&programs->node, cursor->x, cursor->y, &x, &y);
    if (n && n->parent && (*w = n->parent->node.data))
        for (int i = 0; i < CONTROLS; i++)
            if ((*w)->control[i] && &(*w)->control[i]->shown->node == n)
                return i + 1;
    *w = NULL;
    return 0;
}

/* Tell the program under the pointer where it is. This is done here, without a
   happening each time, because a mouse can move a thousand times a second. */
static void pointer_look(uint32_t time)
{
    double x, y;
    struct window *w;
    struct wlr_surface *s = under(&x, &y, &w);
    struct window *its;
    long n = control_under(&its);
    if (its != pointed.w || n != pointed.n) {
        pointed.w = its;
        pointed.n = n;
        struct happening *h = note(l66_HAPPENING_POINTED, its);
        if (h)
            h->number = n;
    }
    if (s) {
        wlr_seat_pointer_notify_enter(seat, s, x, y);
        wlr_seat_pointer_notify_motion(seat, time, x, y);
    } else {
        wlr_cursor_set_xcursor(cursor, pointers, "default");
        wlr_seat_pointer_clear_focus(seat);
    }
}

static void pointer_moved(struct wl_listener *l, void *data)
{
    struct wlr_pointer_motion_event *e = data;
    (void)l;
    awake();
    if (relative)
        wlr_relative_pointer_manager_v1_send_relative_motion(relative, seat, (uint64_t)e->time_msec * 1000,
            e->delta_x, e->delta_y, e->unaccel_dx, e->unaccel_dy);
    if (kept)                           /* it stays where it is */
        return;
    wlr_cursor_move(cursor, &e->pointer->base, e->delta_x, e->delta_y);
    if (!gripping())
        pointer_look(e->time_msec);
}

static void pointer_put(struct wl_listener *l, void *data)
{
    struct wlr_pointer_motion_absolute_event *e = data;
    (void)l;
    awake();
    wlr_cursor_warp_absolute(cursor, &e->pointer->base, e->x, e->y);
    if (!gripping())
        pointer_look(e->time_msec);
}

static void pointer_button(struct wl_listener *l, void *data)
{
    struct wlr_pointer_button_event *e = data;
    double x, y;
    struct window *w;
    (void)l;
    awake();
    if (grip.now) {                     /* any button ends it */
        if (e->state == WL_POINTER_BUTTON_STATE_RELEASED) {
            grip.now = false;
            note_pointer(l66_HAPPENING_DROPPED, NULL);
        }
        return;
    }
    if (e->state == WL_POINTER_BUTTON_STATE_PRESSED) {
        pass_held();                    /* Alt and a click are for the program */
        if (grip.wanted) {
            grip.wanted = false;
            grip.now = true;
            note_pointer(l66_HAPPENING_GRIPPED, NULL);
            return;
        }
        long n = control_under(&w);
        if (n) {
            struct happening *h = note(l66_HAPPENING_CONTROL, w);
            if (h)
                h->number = n;
            return;
        }
        struct wlr_surface *s = under(&x, &y, &w);
        if (w)
            note(l66_HAPPENING_PRESSED, w);
        /* On its name, and not on the program itself. */
        if (w && !s && !w->floats && cursor->y < w->all.y + w->above
            && (e->button == BTN_LEFT || e->button == BTN_RIGHT)) {
            struct happening *h = note_pointer(l66_HAPPENING_GRIPPED, w);
            if (h)
                h->number = e->button == BTN_RIGHT ? 2 : 1;
            grip.now = true;
            return;
        }
    }
    wlr_seat_pointer_notify_button(seat, e->time_msec, e->button, e->state);
}

static void pointer_axis(struct wl_listener *l, void *data)
{
    struct wlr_pointer_axis_event *e = data;
    (void)l;
    awake();
    if (wheel_for_us(e))
        return;
    wlr_seat_pointer_notify_axis(seat, e->time_msec, e->orientation, e->delta, e->delta_discrete, e->source,
                                 e->relative_direction);
}

static void pointer_frame(struct wl_listener *l, void *data)
{
    (void)l;
    (void)data;
    wlr_seat_pointer_notify_frame(seat);
}

static void asked_pointer(struct wl_listener *l, void *data)
{
    struct wlr_seat_pointer_request_set_cursor_event *e = data;
    (void)l;
    if (seat->pointer_state.focused_client == e->seat_client)
        wlr_cursor_set_surface(cursor, e->surface, e->hotspot_x, e->hotspot_y);
}

static void asked_selection(struct wl_listener *l, void *data)
{
    struct wlr_seat_request_set_selection_event *e = data;
    (void)l;
    wlr_seat_set_selection(seat, e->source, e->serial);
}

static void asked_primary(struct wl_listener *l, void *data)
{
    struct wlr_seat_request_set_primary_selection_event *e = data;
    (void)l;
    wlr_seat_set_primary_selection(seat, e->source, e->serial);
}

static void asked_drag(struct wl_listener *l, void *data)
{
    struct wlr_seat_request_start_drag_event *e = data;
    (void)l;
    if (wlr_seat_validate_pointer_grab_serial(seat, e->origin, e->serial))
        wlr_seat_start_pointer_drag(seat, e->drag, e->serial);
    else
        wlr_data_source_destroy(e->drag->source);
}

/* ---- Keys and what has them ---- */

/* The lid of a laptop. */
static void switch_moved(struct wl_listener *l, void *data)
{
    struct wlr_switch_toggle_event *e = data;
    struct ear *ear = wl_container_of(l, ear, heard);
    if (e->switch_type == WLR_SWITCH_TYPE_LID && e->switch_state == WLR_SWITCH_STATE_ON)
        note(l66_HAPPENING_LID_CLOSED, ear->about);
}

static void new_device(struct wl_listener *l, void *data)
{
    struct wlr_input_device *d = data;
    (void)l;
    if (d->type == WLR_INPUT_DEVICE_KEYBOARD) {
        struct wlr_keyboard *k = wlr_keyboard_from_input_device(d);
        /* All but the first are listened to at once. After another console was shown, a
           keyboard only turns up together with the first key pressed on it. */
        if (usual_keys && keyboard_begin(k, usual_layout))
            listen_to_keyboard(k);
        else
            note(l66_HAPPENING_NEW_KEYBOARD, k);
    } else if (d->type == WLR_INPUT_DEVICE_POINTER) {
        if (wlr_input_device_is_libinput(d)) {          /* a touchpad's tap is a click */
            struct libinput_device *l = wlr_libinput_get_device_handle(d);
            if (libinput_device_config_tap_get_finger_count(l) > 0)
                libinput_device_config_tap_set_enabled(l, LIBINPUT_CONFIG_TAP_ENABLED);
        }
        wlr_cursor_attach_input_device(cursor, d);
    } else if (d->type == WLR_INPUT_DEVICE_SWITCH) {
        struct wlr_switch *s = wlr_switch_from_input_device(d);
        listen_to(l66_HAPPENING_LID_CLOSED, s, &s->events.toggle, &d->events.destroy, switch_moved);
    }
}

static bool modifier_held(const char *name)
{
    uint32_t m = !strcmp(name, "Alt") ? WLR_MODIFIER_ALT : !strcmp(name, "Super") ? WLR_MODIFIER_LOGO
               : !strcmp(name, "Shift") ? WLR_MODIFIER_SHIFT : !strcmp(name, "Control") ? WLR_MODIFIER_CTRL : 0;
    if (!m)
        l66_refuse("Modifier. Not one of Alt, Super, Shift and Control");
    return current.mods & m;
}

/* A program is told of a key coming up only if it was told of it going down. */
static void pass_key(void)
{
    uint32_t code = current.key.keycode;
    bool down = current.key.state == WL_KEYBOARD_KEY_STATE_PRESSED;
    if (code >= KEY_CNT || (!down && !passed[code]))
        return;
    passed[code] = down;
    wlr_seat_set_keyboard(seat, current.about);
    wlr_seat_keyboard_notify_key(seat, current.key.time_msec, code, current.key.state);
}

static void pass_modifiers(void)
{
    wlr_seat_set_keyboard(seat, current.about);
    wlr_seat_keyboard_notify_modifiers(seat, &current.held);
}

static long layout_now(void)
{
    struct wlr_keyboard *k = wlr_seat_get_keyboard(seat);
    return k ? (long)k->modifiers.group : 0;
}

/* The next layout of those the keyboard has, or the first. Gives its name. */
static const char *layout_turn(bool on)
{
    struct wlr_keyboard *k = wlr_seat_get_keyboard(seat);
    xkb_layout_index_t many = k && k->keymap ? xkb_keymap_num_layouts(k->keymap) : 0;
    if (!many)
        return "";
    uint32_t n = on ? (k->modifiers.group + 1) % many : 0;
    if (n != k->modifiers.group)
        wlr_keyboard_notify_modifiers(k, k->modifiers.depressed, k->modifiers.latched, k->modifiers.locked, n);
    const char *name = xkb_keymap_layout_get_name(k->keymap, n);
    return name && many > 1 ? name : "";
}

/* Give the keys to a window's program, or to none. */
static void keys_to(struct window *w)
{
    struct wlr_surface *s = w && w->is_open ? window_surface(w) : NULL;

    if (s && s == seat->keyboard_state.focused_surface)
        return;
    if (seat->keyboard_state.focused_surface) {
        struct wlr_xdg_toplevel *t = wlr_xdg_toplevel_try_from_wlr_surface(seat->keyboard_state.focused_surface);
        if (t && t->base->initialized)
            wlr_xdg_toplevel_set_activated(t, false);
#if WLR_HAS_XWAYLAND
        struct wlr_xwayland_surface *x = wlr_xwayland_surface_try_from_wlr_surface(seat->keyboard_state.focused_surface);
        if (x)
            wlr_xwayland_surface_activate(x, false);
#endif
    }
    memset(passed, 0, sizeof passed);
    if (!s) {
        wlr_seat_keyboard_notify_clear_focus(seat);
        keep_pointer(NULL);
        return;
    }
    wlr_scene_node_raise_to_top(&w->tree->node);
    if (w->top) {
        wlr_xdg_toplevel_set_activated(w->top, true);
    } else {
        wlr_xwayland_surface_activate(w->x, true);
        wlr_xwayland_surface_restack(w->x, NULL, XCB_STACK_MODE_ABOVE);
    }
    struct wlr_keyboard *k = wlr_seat_get_keyboard(seat);
    wlr_seat_keyboard_notify_enter(seat, s, NULL, 0, k ? &k->modifiers : NULL);
    keep_pointer(s);
}

/* ---- Programs that use X11 ---- */

#if WLR_HAS_XWAYLAND

static struct wlr_xwayland *xwayland;

static void x_linked(struct wl_listener *l, void *data);

/* A menu or a tip. These are X11's own affair: they say where they go, and nobody
   may argue. */
struct loose {
    struct wlr_xwayland_surface *x;
    struct wlr_scene_tree *tree;
    struct wl_listener linked, unlinked, opened, closed, moved, configure, gone;
};

static void loose_moved(struct wl_listener *l, void *data)
{
    struct loose *o = wl_container_of(l, o, moved);
    (void)data;
    if (o->tree)
        wlr_scene_node_set_position(&o->tree->node, o->x->x, o->x->y);
}

static void loose_opened(struct wl_listener *l, void *data)
{
    struct loose *o = wl_container_of(l, o, opened);
    (void)data;
    o->tree = wlr_scene_subsurface_tree_create(programs, o->x->surface);
    if (o->tree)
        wlr_scene_node_set_position(&o->tree->node, o->x->x, o->x->y);
    if (wlr_xwayland_or_surface_wants_focus(o->x)) {
        struct wlr_keyboard *k = wlr_seat_get_keyboard(seat);
        wlr_seat_keyboard_notify_enter(seat, o->x->surface, NULL, 0, k ? &k->modifiers : NULL);
    }
}

static void loose_closed(struct wl_listener *l, void *data)
{
    struct loose *o = wl_container_of(l, o, closed);
    (void)data;
    bool had = seat->keyboard_state.focused_surface == o->x->surface;
    if (o->tree)
        wlr_scene_node_destroy(&o->tree->node);
    o->tree = NULL;
    if (had)
        note(l66_HAPPENING_KEYS_FREE, NULL);
}

static void loose_linked(struct wl_listener *l, void *data)
{
    struct loose *o = wl_container_of(l, o, linked);
    (void)data;
    wl_signal_add(&o->x->surface->events.map, &o->opened);
    wl_signal_add(&o->x->surface->events.unmap, &o->closed);
}

static void loose_unlinked(struct wl_listener *l, void *data)
{
    struct loose *o = wl_container_of(l, o, unlinked);
    (void)data;
    wl_list_remove(&o->opened.link);
    wl_list_remove(&o->closed.link);
}

static void loose_configure(struct wl_listener *l, void *data)
{
    struct wlr_xwayland_surface_configure_event *e = data;
    (void)l;
    wlr_xwayland_surface_configure(e->surface, e->x, e->y, e->width, e->height);
}

static void loose_gone(struct wl_listener *l, void *data)
{
    struct loose *o = wl_container_of(l, o, gone);
    (void)data;
    wl_list_remove(&o->linked.link);
    wl_list_remove(&o->unlinked.link);
    wl_list_remove(&o->moved.link);
    wl_list_remove(&o->configure.link);
    wl_list_remove(&o->gone.link);
    free(o);
}

/* An ordinary window. */
static void x_opened(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, opened);
    (void)data;
    w->inside = wlr_scene_subsurface_tree_create(w->tree, w->x->surface);
    wlr_scene_node_raise_to_top(&w->popups->node);
    w->is_open = true;
    note(l66_HAPPENING_ASKING, w);
    note(l66_HAPPENING_OPENED, w);
    if (w->x->fullscreen)
        note(l66_HAPPENING_WHOLE_ASKED, w);
}

static void x_closed(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, closed);
    (void)data;
    w->is_open = false;
    if (w->inside)
        wlr_scene_node_destroy(&w->inside->node);
    w->inside = NULL;
    w->wide = w->high = 0;
    note(l66_HAPPENING_CLOSED, w);
}

static void x_commit(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, commit);
    (void)data;
    window_fit(w);
}

static void x_linked(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, linked);
    (void)data;
    wl_signal_add(&w->x->surface->events.map, &w->opened);
    wl_signal_add(&w->x->surface->events.unmap, &w->closed);
    wl_signal_add(&w->x->surface->events.commit, &w->commit);
}

static void x_unlinked(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, unlinked);
    (void)data;
    wl_list_remove(&w->opened.link);
    wl_list_remove(&w->closed.link);
    wl_list_remove(&w->commit.link);
}

/* It asks for a place. Until it is open it may have what it likes, and after that
   it is told again what it has. */
static void x_configure(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, configure);
    struct wlr_xwayland_surface_configure_event *e = data;
    const int edge = w->whole ? 0 : EDGE;
    if (!w->is_open || w->wide == 0)
        wlr_xwayland_surface_configure(w->x, e->x, e->y, e->width, e->height);
    else if (w->floats)
        wlr_xwayland_surface_configure(w->x, (int16_t)(w->all.x + edge), (int16_t)(w->all.y + edge + w->above),
                                       e->width, e->height);
    else
        window_size(w, w->all.x + edge, w->all.y + edge + w->above, w->wide, w->high);
}

static void x_activate(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, activate);
    (void)data;
    if (w->is_open)
        note(l66_HAPPENING_PRESSED, w);
}

static void x_gone(struct wl_listener *l, void *data)
{
    struct window *w = wl_container_of(l, w, gone);
    (void)data;
    w->x = NULL;
    w->is_open = false;
    wl_list_remove(&w->linked.link);
    wl_list_remove(&w->unlinked.link);
    wl_list_remove(&w->configure.link);
    wl_list_remove(&w->activate.link);
    wl_list_remove(&w->gone.link);
    wl_list_remove(&w->fullscreen.link);
    wl_list_remove(&w->title.link);
    wl_list_remove(&w->app.link);
    note(l66_HAPPENING_WINDOW_GONE, w);
}

static void new_x(struct wl_listener *l, void *data)
{
    struct wlr_xwayland_surface *x = data;
    (void)l;
#define HEAR(to, ear, does, signal) (to->ear.notify = does, wl_signal_add(&(signal), &to->ear))
    if (x->override_redirect) {
        struct loose *o = calloc(1, sizeof *o);
        if (!o)
            return;
        o->x = x;
        o->opened.notify = loose_opened;
        o->closed.notify = loose_closed;
        HEAR(o, linked, loose_linked, x->events.associate);
        HEAR(o, unlinked, loose_unlinked, x->events.dissociate);
        HEAR(o, moved, loose_moved, x->events.set_geometry);
        HEAR(o, configure, loose_configure, x->events.request_configure);
        HEAR(o, gone, loose_gone, x->events.destroy);
        return;
    }
    struct window *w = window_new();
    if (!w)
        return;
    w->x = x;
    w->popups = wlr_scene_tree_create(w->tree);
    w->opened.notify = x_opened;
    w->closed.notify = x_closed;
    w->commit.notify = x_commit;
    HEAR(w, linked, x_linked, x->events.associate);
    HEAR(w, unlinked, x_unlinked, x->events.dissociate);
    HEAR(w, configure, x_configure, x->events.request_configure);
    HEAR(w, activate, x_activate, x->events.request_activate);
    HEAR(w, gone, x_gone, x->events.destroy);
    HEAR(w, fullscreen, window_fullscreen, x->events.request_fullscreen);
    HEAR(w, title, window_title, x->events.set_title);
    HEAR(w, app, window_app, x->events.set_class);
#undef HEAR
    note(l66_HAPPENING_NEW_WINDOW, w);
}

#endif

static bool keyboard_ready(struct wlr_keyboard *k, const char *name)
{
    if (!keyboard_begin(k, name))
        return false;
    listen_to_keyboard(k);
    wlr_seat_set_keyboard(seat, k);
    return true;
}

/* ---- Putting it together ---- */

/* Make everything that programs can ask for. Gives the name they find us by. */
static const char *offer(struct wl_display *d, struct wlr_backend *b, struct wlr_renderer *r, struct wlr_scene *s)
{
    static struct wl_listener ear[12];
    int n = 0;

    scene = s;
    programs = wlr_scene_tree_create(&s->tree);
    wlr_renderer_init_wl_display(r, d);
    struct wlr_compositor *compositor = wlr_compositor_create(d, 5, r);
    wlr_subcompositor_create(d);
    wlr_data_device_manager_create(d);
    wlr_primary_selection_v1_device_manager_create(d);
    wlr_viewporter_create(d);
    wlr_fractional_scale_manager_v1_create(d, 1);
    layout = wlr_output_layout_create(d);
    wlr_xdg_output_manager_v1_create(d, layout);
    struct wlr_xdg_shell *shell = wlr_xdg_shell_create(d, 3);
    struct wlr_xdg_decoration_manager_v1 *trims = wlr_xdg_decoration_manager_v1_create(d);
    /* GTK asks in a way of its own whether to draw its edges. */
    wlr_server_decoration_manager_set_default_mode(wlr_server_decoration_manager_create(d),
                                                   WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);
    seat = wlr_seat_create(d, "seat0");
    wlr_seat_set_capabilities(seat, WL_SEAT_CAPABILITY_KEYBOARD | WL_SEAT_CAPABILITY_POINTER);
    cursor = wlr_cursor_create();
    wlr_cursor_attach_output_layout(cursor, layout);
    pointers = wlr_xcursor_manager_create(NULL, 24);
#define HEAR(does, signal) (ear[n].notify = does, wl_signal_add(&(signal), &ear[n++]))
    HEAR(new_window, shell->events.new_toplevel);
    HEAR(new_popup, shell->events.new_popup);
    HEAR(new_trim, trims->events.new_toplevel_decoration);
    HEAR(new_device, b->events.new_input);
    HEAR(pointer_moved, cursor->events.motion);
    HEAR(pointer_put, cursor->events.motion_absolute);
    HEAR(pointer_button, cursor->events.button);
    HEAR(pointer_axis, cursor->events.axis);
    HEAR(pointer_frame, cursor->events.frame);
    HEAR(asked_pointer, seat->events.request_set_cursor);
    HEAR(asked_selection, seat->events.request_set_selection);
    HEAR(asked_primary, seat->events.request_set_primary_selection);
#undef HEAR
    offer_the_rest(d);
    static struct wl_listener drag = {.notify = asked_drag};
    wl_signal_add(&seat->events.request_start_drag, &drag);
    const char *name = wl_display_add_socket_auto(d);
    if (name)
        setenv("WAYLAND_DISPLAY", name, 1);
    /* A server for X11 programs, which isn't started until one asks for it. */
#if WLR_HAS_XWAYLAND
    static struct wl_listener heard_x = {.notify = new_x};
    if (access("/usr/bin/Xwayland", X_OK) == 0 || getenv("WLR_XWAYLAND"))
        xwayland = wlr_xwayland_create(d, compositor, true);
    if (xwayland) {
        wl_signal_add(&xwayland->events.new_surface, &heard_x);
        wlr_xwayland_set_seat(xwayland, seat);
    }
#else
    (void)compositor;
#endif
    return name;
}

/* Add a screen to the right of any others, and the part of the scene it shows. */
static struct wlr_scene_output *view_new(struct wlr_output *o)
{
    static struct wlr_scene_output_layout *joined;
    if (!joined)
        joined = wlr_scene_attach_output_layout(scene, layout);
    struct wlr_output_layout_output *place = wlr_output_layout_add_auto(layout, o);
    struct wlr_scene_output *v = wlr_scene_output_create(scene, o);
    if (place && v)
        wlr_scene_output_layout_add_output(joined, place, v);
    return v;
}

/* ---- The time ---- */

static struct wl_event_source *minute;

static int minute_over(void *data)
{
    struct timespec now;
    (void)data;
    clock_gettime(CLOCK_REALTIME, &now);
    wl_event_source_timer_update(minute, (int)((60 - now.tv_sec % 60) * 1000 - now.tv_nsec / 1000000) + 20);
    note(l66_HAPPENING_MINUTE, NULL);
    return 0;
}

static void count_minutes(struct wl_display *d)
{
    minute = wl_event_loop_add_timer(wl_display_get_event_loop(d), minute_over, NULL);
    minute_over(NULL);
}

static struct wl_event_source *moment;

static int moment_over(void *data)
{
    (void)data;
    note(l66_HAPPENING_MOMENT, NULL);
    return 0;
}

static void tell_in(struct wl_display *d, long thousandths)
{
    if (!moment)
        moment = wl_event_loop_add_timer(wl_display_get_event_loop(d), moment_over, NULL);
    if (moment)
        wl_event_source_timer_update(moment, (int)thousandths);
}

static void tell_soon(long thousandths) { tell_in(seat->display, thousandths); }

static const char *clock_now(void)
{
    static char out[16];
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    strftime(out, sizeof out, "%H:%M", &t);
    return out;
}

/* The board is on this screen: put it first, and draw letters for it. */
static void main_screen(struct wlr_output *o)
{
    wlr_output_layout_add(layout, o, 0, 0);
    scale = o->scale;
}

/* Have a program look like the rest. This is all in its surroundings, so nothing
   is installed, and the same program on another desktop looks as it always did. */
static void dress(const char *share)
{
    char words[4096];
    const char *was = getenv("XDG_DATA_DIRS");
    snprintf(words, sizeof words, "%s:%s", share, was && *was ? was : "/usr/local/share:/usr/share");
    setenv("XDG_DATA_DIRS", words, 1);
    snprintf(words, sizeof words, "%s/fonts.conf", share);
    setenv("FONTCONFIG_FILE", words, 1);
    setenv("GTK_THEME", "Mondas", 1);
    /* Both versions of Qt look for their own half, and pass over the other. */
    snprintf(words, sizeof words, "%s/qt6:%s/qt5", share, share);
    setenv("QT_PLUGIN_PATH", words, 1);
    setenv("QT_STYLE_OVERRIDE", "mondas", 1);
    unsetenv("QT_QPA_PLATFORMTHEME");
    setenv("QT_QPA_PLATFORM", "wayland;xcb", 1);
    setenv("QT_WAYLAND_DISABLE_WINDOWDECORATION", "1", 1);
    setenv("GTK_OVERLAY_SCROLLING", "0", 1);
    setenv("GDK_BACKEND", "wayland,x11", 1);
    /* Programs made with Electron, such as Discord, draw at the screen's true size only
       if they speak to us directly. The first is what Electron itself reads, and the
       second what nixpkgs starts them by. */
    setenv("ELECTRON_OZONE_PLATFORM_HINT", "auto", 1);
    setenv("NIXOS_OZONE_WL", "1", 1);
    setenv("MOZ_ENABLE_WAYLAND", "1", 1);
    /* These lead to our own drivers and libraries, which are no good to others. */
    unsetenv("__EGL_VENDOR_LIBRARY_FILENAMES");
    unsetenv("GBM_BACKENDS_PATH");
    unsetenv("WLR_RENDERER");
    unsetenv("LIBSEAT_BACKEND");
    /* Our own programs can be called by name, after everything else that can. The
       editor is for whatever wants one, unless something has been chosen already. */
    was = getenv("PATH");
    snprintf(words, sizeof words, "%s:%s/../../apps", was && *was ? was : "/usr/local/bin:/usr/bin:/bin", share);
    setenv("PATH", words, 1);
    snprintf(words, sizeof words, "%s/../../apps/edit", share);
    if (!access(words, X_OK)) {
        setenv("EDITOR", words, 0);
        setenv("VISUAL", words, 0);
    }
}

/* Start a program: its words, one to a line. It belongs to nobody afterwards, and
   goes on by itself. Gives false if it couldn't be started. */
static bool run_words(const char *words, const char *share)
{
    char *copy = strdup(words), *word[64], *rest;
    int n = 0, end[2], failed = 0;

    for (char *w = copy ? strtok_r(copy, "\n", &rest) : NULL; w && n < 63; w = strtok_r(NULL, "\n", &rest))
        word[n++] = w;
    word[n] = NULL;
    if (!n || pipe2(end, O_CLOEXEC)) {
        free(copy);
        return false;
    }
    pid_t child = fork();
    if (child == 0) {
        if (fork() == 0) {
            sigset_t none;
            sigemptyset(&none);
            sigprocmask(SIG_SETMASK, &none, NULL);
            setsid();
            /* Ours, and not that of a desktop around us. */
            unsetenv("DISPLAY");
#if WLR_HAS_XWAYLAND
            if (xwayland)
                setenv("DISPLAY", xwayland->display_name, 1);
#endif
            dress(share);
            execvp(word[0], word);
            failed = errno;
            if (write(end[1], &failed, sizeof failed) < 0)
                _exit(126);
        }
        _exit(127);
    }
    close(end[1]);
    if (child < 0 || read(end[0], &failed, sizeof failed) > 0)
        failed = 1;
    close(end[0]);
    if (child > 0)
        waitpid(child, NULL, 0);
    free(copy);
    return !failed;
}

static void finish(struct wl_display *d, struct wlr_backend *b)
{
    orders_end();
#if WLR_HAS_XWAYLAND
    if (xwayland)
        wlr_xwayland_destroy(xwayland);
    xwayland = NULL;
#endif
    wl_display_destroy_clients(d);
    wlr_backend_destroy(b);
    wl_display_destroy(d);
}

#endif
