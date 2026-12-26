/*
 * What a compositor needs to be lived with, beyond showing windows: turning the
 * screen off when nobody is there, a code to lock with, notices from programs, and
 * the smaller things that programs ask for. It is part of wlroots.h.
 */

/* ---- Is anybody there? ---- */

static struct wlr_idle_notifier_v1 *idle_notifier;
static struct wlr_idle_inhibit_manager_v1 *busy;
static uint32_t last_input;             /* when something was last touched      */
static bool screens_off;

static void screens_turn(bool on)
{
    struct wlr_output_layout_output *o;
    if (screens_off == !on || !layout)
        return;
    screens_off = !on;
    wl_list_for_each(o, &layout->outputs, link) {
        struct wlr_output_state s;
        wlr_output_state_init(&s);
        wlr_output_state_set_enabled(&s, on);
        wlr_output_commit_state(o->output, &s);
        wlr_output_state_finish(&s);
        if (on)
            wlr_output_schedule_frame(o->output);
    }
}

/* Something was touched. This happens very often, so it does next to nothing. */
static void awake(void)
{
    last_input = milliseconds();
    if (idle_notifier)
        wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
    if (screens_off)
        screens_turn(true);
}

/* How many seconds nothing has been touched for. A program that is showing a film
   can ask not to be interrupted, and then it is 0, if its window can be seen. */
static long idle_seconds(void)
{
    struct wlr_idle_inhibitor_v1 *i;
    if (busy)
        wl_list_for_each(i, &busy->inhibitors, link) {
            struct wlr_xdg_toplevel *t;
            struct wlr_surface *s = wlr_surface_get_root_surface(i->surface);
            if (s && s->mapped && (t = wlr_xdg_toplevel_try_from_wlr_surface(s)) && t->base->data) {
                int x, y;
                struct wlr_scene_tree *tree = t->base->data;
                if (wlr_scene_node_coords(&tree->node, &x, &y))
                    return 0;
            }
        }
    return last_input ? (long)((milliseconds() - last_input) / 1000) : 0;
}

/* ---- Locking ---- */

static void programs_shown(bool shown)
{
    wlr_scene_node_set_enabled(&programs->node, shown);
}

/* A code is kept only as what crypt makes of it, which can't be turned back. */
static const char *code_kept_as(const char *code)
{
    char salt[CRYPT_GENSALT_OUTPUT_SIZE];
    const char *made = crypt_gensalt_rn("$y$", 0, NULL, 0, salt, sizeof salt) ? crypt(code, salt) : NULL;
    return made && *made != '*' ? made : "";
}

static bool code_matches(const char *code, const char *kept_as)
{
    const char *made = *kept_as ? crypt(code, kept_as) : NULL;
    size_t n = strlen(kept_as);
    unsigned char apart = 0;
    if (!made || *made == '*' || strlen(made) != n)
        return false;
    for (size_t i = 0; i < n; i++)      /* all of it, however soon they differ */
        apart |= (unsigned char)(made[i] ^ kept_as[i]);
    return !apart;
}

/* ---- Moving along the board ---- */

/* With Alt held, a wheel moves along, and so do three fingers on a
   touchpad at any time. A column for every so much. */
static double along;

static void moved_along(double by, double column)
{
    along += by;
    long n = (long)(along / column);
    if (!n)
        return;
    along -= (double)n * column;
    struct happening *h = note(l66_HAPPENING_ALONG, NULL);
    if (h)
        h->number = n;
}

/* Gives whether the wheel was for us. */
static bool wheel_for_us(struct wlr_pointer_axis_event *e)
{
    struct wlr_keyboard *k = wlr_seat_get_keyboard(seat);
    if (!k || !(wlr_keyboard_get_modifiers(k) & WLR_MODIFIER_ALT))
        return false;
    tap.waits = false;                  /* it was held for this, and not tapped */
    moved_along(e->delta, 15);
    return true;
}

static struct wlr_pointer_gestures_v1 *gestures;
static bool swiping;

static void swipe_begun(struct wl_listener *l, void *data)
{
    struct wlr_pointer_swipe_begin_event *e = data;
    (void)l;
    awake();
    swiping = e->fingers == 3;
    along = 0;
    if (!swiping)
        wlr_pointer_gestures_v1_send_swipe_begin(gestures, seat, e->time_msec, e->fingers);
}

static void swipe_moved(struct wl_listener *l, void *data)
{
    struct wlr_pointer_swipe_update_event *e = data;
    (void)l;
    if (swiping)
        moved_along(-e->dx, 90);        /* the board goes with the fingers */
    else
        wlr_pointer_gestures_v1_send_swipe_update(gestures, seat, e->time_msec, e->dx, e->dy);
}

static void swipe_ended(struct wl_listener *l, void *data)
{
    struct wlr_pointer_swipe_end_event *e = data;
    (void)l;
    if (!swiping)
        wlr_pointer_gestures_v1_send_swipe_end(gestures, seat, e->time_msec, e->cancelled);
    swiping = false;
}

static void pinch_begun(struct wl_listener *l, void *data)
{
    struct wlr_pointer_pinch_begin_event *e = data;
    (void)l;
    wlr_pointer_gestures_v1_send_pinch_begin(gestures, seat, e->time_msec, e->fingers);
}

static void pinch_moved(struct wl_listener *l, void *data)
{
    struct wlr_pointer_pinch_update_event *e = data;
    (void)l;
    wlr_pointer_gestures_v1_send_pinch_update(gestures, seat, e->time_msec, e->dx, e->dy, e->scale, e->rotation);
}

static void pinch_ended(struct wl_listener *l, void *data)
{
    struct wlr_pointer_pinch_end_event *e = data;
    (void)l;
    wlr_pointer_gestures_v1_send_pinch_end(gestures, seat, e->time_msec, e->cancelled);
}

/* ---- What a window's program is ---- */

static const char *window_class(struct window *w)
{
    const char *n = w->top ? w->top->app_id : w->x ? w->x->class : NULL;
    return clean(n ? n : "");
}

static int window_pid(struct window *w)
{
    pid_t p = 0;
#if WLR_HAS_XWAYLAND
    if (w->x)
        return w->x->pid;
#endif
    if (w->top)
        wl_client_get_credentials(wl_resource_get_client(w->top->resource), &p, NULL, NULL);
    return p;
}

/* How much memory its program has to itself, in megabytes, or 0 if that isn't known. */
static long window_memory(struct window *w)
{
    char name[64];
    long all = 0, held = 0, shared = 0;
    snprintf(name, sizeof name, "/proc/%d/statm", window_pid(w));
    FILE *f = fopen(name, "r");
    if (!f)
        return 0;
    if (fscanf(f, "%ld %ld %ld", &all, &held, &shared) != 3)
        held = shared = 0;
    fclose(f);
    return (held - shared) * (sysconf(_SC_PAGESIZE) / 1024) / 1024;
}

/* ---- Notices ---- */

/* Programs tell people things over D-Bus, by a name that whoever shows them has.
   There is nothing to press on one here, so all that is offered is the words. */
static DBusConnection *bus;
static uint32_t notice_number;

/* The words of one line, with any markup left out. */
static void add_words(char *to, size_t size, const char *from)
{
    size_t n = strlen(to);
    bool in_tag = false;
    if (n && *from && n + 3 < size)
        n += (size_t)snprintf(to + n, size - n, ". ");
    for (; *from && n + 1 < size; from++) {
        if (*from == '<')
            in_tag = true;
        else if (*from == '>' && in_tag)
            in_tag = false;
        else if (!in_tag)
            to[n++] = (unsigned char)*from < 32 ? ' ' : *from;
    }
    to[n] = 0;
}

static DBusHandlerResult bus_heard(DBusConnection *c, DBusMessage *m, void *data)
{
    const char *who = "org.freedesktop.Notifications";
    DBusMessage *answer = NULL;
    (void)data;

    if (dbus_message_is_method_call(m, who, "Notify")) {
        const char *app = "", *icon = "", *title = "", *body = "";
        dbus_uint32_t replaces = 0;
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &app, DBUS_TYPE_UINT32, &replaces, DBUS_TYPE_STRING, &icon,
                                  DBUS_TYPE_STRING, &title, DBUS_TYPE_STRING, &body, DBUS_TYPE_INVALID)) {
            struct happening *h = note(l66_HAPPENING_NOTICE, NULL);
            if (h) {
                *h->words = 0;
                add_words(h->words, sizeof h->words, app);
                add_words(h->words, sizeof h->words, title);
                add_words(h->words, sizeof h->words, body);
                h->number = replaces ? (long)replaces : (long)++notice_number;
            }
        }
        dbus_uint32_t id = replaces ? replaces : notice_number;
        if ((answer = dbus_message_new_method_return(m)))
            dbus_message_append_args(answer, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(m, who, "GetCapabilities")) {
        const char *can[] = {"body"}, **list = can;
        if ((answer = dbus_message_new_method_return(m)))
            dbus_message_append_args(answer, DBUS_TYPE_ARRAY, DBUS_TYPE_STRING, &list, 1, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(m, who, "GetServerInformation")) {
        const char *name = "Mondas WC", *maker = "Mondas", *version = "1", *spec = "1.2";
        if ((answer = dbus_message_new_method_return(m)))
            dbus_message_append_args(answer, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &maker, DBUS_TYPE_STRING, &version,
                                     DBUS_TYPE_STRING, &spec, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(m, who, "CloseNotification"))
        answer = dbus_message_new_method_return(m);
    else
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (answer) {
        dbus_connection_send(c, answer, NULL);
        dbus_message_unref(answer);
    }
    return DBUS_HANDLER_RESULT_HANDLED;
}

static struct wl_event_source *bus_source;

static int bus_ready(int fd, uint32_t mask, void *data)
{
    (void)fd;
    (void)data;
    bool open = !(mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR)) && dbus_connection_read_write(bus, 0);
    while (dbus_connection_dispatch(bus) == DBUS_DISPATCH_DATA_REMAINS)
        ;
    dbus_connection_flush(bus);
    if (!open) {                        /* the bus has gone */
        wl_event_source_remove(bus_source);
        dbus_connection_unref(bus);
        bus = NULL;
    }
    return 0;
}

/* Be the one who shows notices, if there is a bus and nobody else does. */
static bool hear_notices(struct wl_display *d)
{
    int fd;
    if (!getenv("DBUS_SESSION_BUS_ADDRESS") || !(bus = dbus_bus_get(DBUS_BUS_SESSION, NULL)))
        return false;
    dbus_connection_set_exit_on_disconnect(bus, false);
    if (dbus_bus_request_name(bus, "org.freedesktop.Notifications", DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL)
            != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER || !dbus_connection_get_unix_fd(bus, &fd)) {
        dbus_connection_unref(bus);
        bus = NULL;
        return false;
    }
    dbus_connection_add_filter(bus, bus_heard, NULL, NULL);
    dbus_connection_flush(bus);
    bus_source = wl_event_loop_add_fd(wl_display_get_event_loop(d), fd, WL_EVENT_READABLE, bus_ready, NULL);
    return true;
}

/* ---- Orders from programs ---- */

/* A program that this person runs can give an order, as Gern does: a line for each, written
   into a pipe that has a name. Nobody else can open it. It is held open for writing here as
   well, so that it doesn't end when a program that wrote to it does. */
static char orders_name[108];
static int orders = -1;

static int order_ready(int fd, uint32_t mask, void *data)
{
    static char line[400];
    static size_t have;
    static bool too_long;
    char got[1024];
    ssize_t n;
    (void)mask;
    (void)data;
    while ((n = read(fd, got, sizeof got)) > 0)
        for (ssize_t i = 0; i < n; i++)
            if (got[i] == '\n') {
                struct happening *h = have && !too_long ? note(l66_HAPPENING_ORDERED, NULL) : NULL;
                if (h) {
                    memcpy(h->words, line, have);       /* the rest of it is 0 */
                }
                have = 0;
                too_long = false;
            } else if (have < sizeof line - 1)
                line[have++] = got[i];
            else
                too_long = true;
    return 0;
}

static void orders_end(void)
{
    char listed[120];
    if (orders < 0)
        return;
    unlink(orders_name);
    snprintf(listed, sizeof listed, "%s.windows", orders_name);
    unlink(listed);
}

static const char *hear_orders(struct wl_display *d)
{
    const char *folder = getenv("XDG_RUNTIME_DIR"), *name = getenv("WAYLAND_DISPLAY");
    if (!folder || !name || (size_t)snprintf(orders_name, sizeof orders_name, "%s/mondas-%s", folder, name) >= sizeof orders_name)
        return "";
    unlink(orders_name);                /* one that was left behind */
    if (mkfifo(orders_name, 0600) || (orders = open(orders_name, O_RDWR | O_NONBLOCK | O_CLOEXEC)) < 0)
        return "";
    setenv("MONDAS_ORDERS", orders_name, 1);
    wl_event_loop_add_fd(wl_display_get_event_loop(d), orders, WL_EVENT_READABLE, order_ready, NULL);
    return orders_name;
}

/* ---- The smaller things ---- */

/* A program would like the pointer to look like something. */
static void asked_shape(struct wl_listener *l, void *data)
{
    struct wlr_cursor_shape_manager_v1_request_set_shape_event *e = data;
    (void)l;
    if (seat->pointer_state.focused_client == e->seat_client)
        wlr_cursor_set_xcursor(cursor, pointers, wlr_cursor_shape_v1_name(e->shape));
}

/* A program asks for one of its windows to be looked at, such as a browser that was
   given an address by another. */
static void asked_activation(struct wl_listener *l, void *data)
{
    struct wlr_xdg_activation_v1_request_activate_event *e = data;
    struct wlr_xdg_toplevel *t = wlr_xdg_toplevel_try_from_wlr_surface(e->surface);
    struct window *w;
    (void)l;
    if (t && e->token->seat)            /* only if somebody pressed something for it */
        wl_list_for_each(w, &windows, link)
            if (w->top == t && w->is_open)
                note(l66_HAPPENING_PRESSED, w);
}

/* A game or a drawing program can keep the pointer, while its window has the keys. */
static struct wlr_relative_pointer_manager_v1 *relative;
static struct wlr_pointer_constraints_v1 *constraints;
static struct wlr_pointer_constraint_v1 *kept;

static void keep_pointer(struct wlr_surface *s)
{
    struct wlr_pointer_constraint_v1 *c = constraints && s
        ? wlr_pointer_constraints_v1_constraint_for_surface(constraints, s, seat) : NULL;
    if (c == kept)
        return;
    if (kept)
        wlr_pointer_constraint_v1_send_deactivated(kept);
    if ((kept = c))
        wlr_pointer_constraint_v1_send_activated(c);
}

struct keeping { struct wl_listener gone; struct wlr_pointer_constraint_v1 *c; };

static void keeping_gone(struct wl_listener *l, void *data)
{
    struct keeping *k = wl_container_of(l, k, gone);
    (void)data;
    if (kept == k->c)
        kept = NULL;
    wl_list_remove(&k->gone.link);
    free(k);
}

static void new_keeping(struct wl_listener *l, void *data)
{
    struct keeping *k = calloc(1, sizeof *k);
    (void)l;
    if (!k)
        return;
    k->c = data;
    k->gone.notify = keeping_gone;
    wl_signal_add(&k->c->events.destroy, &k->gone);
    keep_pointer(seat->keyboard_state.focused_surface);
}

static void offer_the_rest(struct wl_display *d)
{
    static struct wl_listener ear[10];
    int n = 0;
#define HEAR(does, signal) (ear[n].notify = does, wl_signal_add(&(signal), &ear[n++]))
    HEAR(asked_shape, wlr_cursor_shape_manager_v1_create(d, 1)->events.request_set_shape);
    HEAR(asked_activation, wlr_xdg_activation_v1_create(d)->events.request_activate);
    constraints = wlr_pointer_constraints_v1_create(d);
    HEAR(new_keeping, constraints->events.new_constraint);
    gestures = wlr_pointer_gestures_v1_create(d);
    HEAR(swipe_begun, cursor->events.swipe_begin);
    HEAR(swipe_moved, cursor->events.swipe_update);
    HEAR(swipe_ended, cursor->events.swipe_end);
    HEAR(pinch_begun, cursor->events.pinch_begin);
    HEAR(pinch_moved, cursor->events.pinch_update);
    HEAR(pinch_ended, cursor->events.pinch_end);
#undef HEAR
    relative = wlr_relative_pointer_manager_v1_create(d);
    idle_notifier = wlr_idle_notifier_v1_create(d);
    busy = wlr_idle_inhibit_v1_create(d);
    wlr_screencopy_manager_v1_create(d);                /* pictures of the screen   */
    wlr_data_control_manager_v1_create(d);              /* wl-copy and wl-paste     */
    wlr_single_pixel_buffer_manager_v1_create(d);
}
