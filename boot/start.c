/* What the computer's firmware runs to start Mondas.
 *
 * It reads three files that are beside it on the disk: the kernel, the archive that
 * holds init and the first parts of the kernel, and a line of words for the kernel.
 * Then it hands over. Choosing between systems is done later, by init: by then there
 * is a keyboard and a screen that work the same on every computer.
 *
 * This is C, and not LOGIC 66, because there is no Linux under it yet, and because
 * the firmware calls it back. Nothing here may hold an address that was worked out
 * beforehand: it is loaded wherever there is room.
 */

typedef unsigned char U8;
typedef unsigned short U16;             /* also a letter, as the firmware has them */
typedef unsigned int U32;
typedef unsigned long long U64;
typedef struct { U32 a; U16 b, c; U8 d[8]; } Guid;

#define FIRMWARE __attribute__((ms_abi))        /* it passes values its own way */
#define FAILED(x) ((long long)(x) < 0)

/* Only what is used of the firmware's tables. The rest is counted, not named. */
typedef struct Console {
    void *reset;
    U64 (FIRMWARE *print)(struct Console *, const U16 *);
} Console;

typedef struct Keys {
    void *reset;
    U64 (FIRMWARE *read)(struct Keys *, void *);
    void *pressed;
} Keys;

typedef struct {
    U8 head[24];
    void *before[2];
    U64 (FIRMWARE *take_pages)(int how, int sort, U64 pages, U64 *place);
    U64 (FIRMWARE *give_pages)(U64 place, U64 pages);
    void *some[5];
    U64 (FIRMWARE *wait)(U64 count, void **events, U64 *which);
    void *more[3];
    U64 (FIRMWARE *install)(void **handle, const Guid *, int sort, void *);
    void *others[2];
    U64 (FIRMWARE *ask)(void *handle, const Guid *, void **);
    void *rest[5];
    U64 (FIRMWARE *load)(U8 by_choice, void *parent, void *path, void *from, U64 size, void **image);
    U64 (FIRMWARE *start)(void *image, U64 *size, U16 **words);
} Services;

typedef struct {
    U8 head[24];
    void *maker;
    U32 version;
    void *keys_handle;
    Keys *keys;
    void *console_handle;
    Console *console;
    void *error_handle, *error;
    void *runtime;
    Services *boot;
} Table;

typedef struct {
    U32 version;
    void *parent;
    Table *table;
    void *disk;                         /* what it was loaded from */
    void *path, *reserved;
    U32 line_size;
    void *line;
} Image;

typedef struct File {
    U64 version;
    U64 (FIRMWARE *open)(struct File *, struct File **, const U16 *name, U64 how, U64 sort);
    U64 (FIRMWARE *close)(struct File *);
    void *remove;
    U64 (FIRMWARE *read)(struct File *, U64 *size, void *to);
    void *write;
    U64 (FIRMWARE *tell)(struct File *, U64 *);
    U64 (FIRMWARE *seek)(struct File *, U64);
} File;

typedef struct Folder {
    U64 version;
    U64 (FIRMWARE *open)(struct Folder *, File **);
} Folder;

/* What the kernel asks for its archive. */
typedef struct Giver {
    U64 (FIRMWARE *give)(struct Giver *, void *path, U8 by_choice, U64 *size, void *to);
} Giver;

static const Guid image_guid  = {0x5B1B31A1, 0x9562, 0x11D2, {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const Guid folder_guid = {0x964E5B22, 0x6459, 0x11D2, {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const Guid path_guid   = {0x09576E91, 0x6D3F, 0x11D2, {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static const Guid giver_guid  = {0x4006C0C1, 0xFCB3, 0x403E, {0x99, 0x6D, 0x4A, 0x6C, 0x87, 0x24, 0xE0, 0x6D}};

/* The name that Linux looks for its archive under: a path of one step, which is this
   number of the kernel's own, and an end. */
static struct __attribute__((packed)) { U8 sort, what; U16 size; Guid guid; U8 end[4]; } archive_path = {
    4, 3, 20, {0x5568E427, 0x68FC, 0x4F3D, {0xAC, 0x74, 0xCA, 0x55, 0x52, 0x31, 0xCC, 0x68}}, {0x7F, 0xFF, 4, 0}
};

static Table *table;
static File *root;
static U8 *archive;
static U64 archive_size;

/* The compiler may ask for these by itself. */
void *memcpy(void *to, const void *from, unsigned long n)
{
    U8 *t = to;
    const U8 *f = from;
    while (n--)
        *t++ = *f++;
    return to;
}

static void say(const U16 *text)
{
    table->console->print(table->console, text);
}

/* Say what went wrong, and give the firmware its turn once a key is pressed. */
static U64 stop(const U16 *what, const U16 *why)
{
    U64 which;
    say(u"\r\n Mondas can't start\r\n\r\n    Reason.    ");
    say(what);
    say(why);
    say(u"\r\n    Any key goes on without it\r\n");
    table->boot->wait(1, &table->keys->pressed, &which);
    return 0x8000000000000001ull;
}

/* The whole of a file, with room for a zero after it, or 0. */
static U8 *whole(const U16 *name, U64 *size)
{
    File *f;
    U64 place = 0, got = 0, all = 0;
    if (FAILED(root->open(root, &f, name, 1, 0)))
        return 0;
    if (FAILED(f->seek(f, ~0ull)) || FAILED(f->tell(f, &all)) || FAILED(f->seek(f, 0))
        || FAILED(table->boot->take_pages(0, 2, all / 4096 + 1, &place)))
        return 0;
    while (got < all) {                 /* some firmware can't read much at once */
        U64 n = all - got < 1048576 ? all - got : 1048576;
        if (FAILED(f->read(f, &n, (U8 *)place + got)) || !n)
            return 0;
        got += n;
    }
    f->close(f);
    *size = all;
    return (U8 *)place;
}

/* The kernel asks twice: how large it is, and then for the thing itself. */
static U64 FIRMWARE give_archive(Giver *g, void *path, U8 by_choice, U64 *size, void *to)
{
    (void)g, (void)path;
    if (by_choice || !size)
        return 0x8000000000000002ull;
    if (!to || *size < archive_size) {
        *size = archive_size;
        return 0x8000000000000005ull;   /* too small */
    }
    memcpy(to, archive, archive_size);
    *size = archive_size;
    return 0;
}

U64 FIRMWARE start_mondas(void *self, Table *t)
{
    static Giver giver;
    static U16 line[2048];
    Image *image, *kernel_image;
    Folder *folder;
    void *kernel, *path = 0, *handle = 0;
    U64 kernel_size, line_size, n = 0;
    U8 *plain, *code;

    table = t;
    if (FAILED(t->boot->ask(self, &image_guid, (void **)&image))
        || FAILED(t->boot->ask(image->disk, &folder_guid, (void **)&folder)) || FAILED(folder->open(folder, &root)))
        return stop(u"Its own disk", u". Not readable");
    if (!(code = whole(u"\\mondas\\kernel", &kernel_size)))
        return stop(u"The kernel", u". Not readable");
    if (!(archive = whole(u"\\mondas\\archive", &archive_size)))
        return stop(u"The archive", u". Not readable");
    if (!(plain = whole(u"\\mondas\\line", &line_size)))
        return stop(u"The kernel's line", u". Not readable");

    t->boot->ask(image->disk, &path_guid, &path);
    n = t->boot->load(0, self, path, code, kernel_size, &kernel);
    if (FAILED(n)) {
        /* 15 is "access denied" and 26 "security violation". */
        int secure = (n & 255) == 15 || (n & 255) == 26;
        return stop(u"The kernel", secure ? u". Refused by Secure Boot, which has to be off" : u". Refused by the firmware");
    }
    t->boot->give_pages((U64)code, kernel_size / 4096 + 1);

    for (n = 0; n < line_size && n < 2047 && plain[n] >= ' '; n++)
        line[n] = plain[n];
    if (FAILED(t->boot->ask(kernel, &image_guid, (void **)&kernel_image)))
        return stop(u"The kernel", u". Can't be given its line");
    kernel_image->line = line;
    kernel_image->line_size = (U32)(n + 1) * 2;

    giver.give = give_archive;
    if (FAILED(t->boot->install(&handle, &path_guid, 0, &archive_path))
        || FAILED(t->boot->install(&handle, &giver_guid, 0, &giver)))
        return stop(u"The archive", u". Can't be handed over");
    t->boot->start(kernel, 0, 0);
    return stop(u"The kernel", u". Gave up");
}
