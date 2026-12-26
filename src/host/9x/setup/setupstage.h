/* Images are seekable files. A single shared buffer carries bulk data. */
#define BLOCK_SIZE 4096
typedef struct {
    int fd, opened, error;
    long size, pos;
} IMAGE;

static int image_free(IMAGE *im)
{
    int error = im->error;
    if (im->opened && close(im->fd))
        error = 1;
    memset(im, 0, sizeof(*im));
    return error ? -1 : 0;
}

static size_t image_read(void *buf, size_t n, IMAGE *im)
{
    if (!im->opened || im->pos < 0 || im->pos > im->size ||
        (long)n > im->size - im->pos ||
        lseek(im->fd, im->pos, SEEK_SET) != im->pos ||
        read(im->fd, buf, n) != (int)n) {
        im->error = 1;
        return 0;
    }
    im->pos += n;
    return n;
}

static size_t image_write(const void *buf, size_t n, IMAGE *im)
{
    /* A zero-byte DOS write truncates at the current position. */
    if (!n)
        return 0;
    if (!im->opened || im->pos < 0 || im->pos > im->size ||
        lseek(im->fd, im->pos, SEEK_SET) != im->pos ||
        write(im->fd, buf, n) != (int)n) {
        im->error = 1;
        return 0;
    }
    im->pos += n;
    if (im->pos > im->size)
        im->size = im->pos;
    return n;
}

static char __far image_buffer[BLOCK_SIZE];

static int image_load(IMAGE *im, const char *path)
{
    im->fd = open(path, O_RDONLY | O_BINARY, 0);
    if (im->fd >= 0) {
        im->opened = 1;
        im->size = filelength(im->fd);
        if (im->size >= 0)
            return 0;
        image_free(im);
    }
    printf("  Cannot read %s\n", path);  /* DRAFT */
    return -1;
}

static int image_transfer(IMAGE *dst, IMAGE *src, long pos, long length)
{
    src->pos = pos;
    if (length < 0)
        return 0;
    while (length) {
        size_t n = length > BLOCK_SIZE ? BLOCK_SIZE : (size_t)length;
        if (image_read(image_buffer, n, src) != n ||
            image_write(image_buffer, n, dst) != n)
            return 0;
        length -= n;
    }
    return 1;
}

static int present(const char *path)
{
    unsigned attr;
    return !_dos_getfileattr(path, &attr);
}

/* Use a separate staging name and rollback name for each destination.
   Existing files at either name are grounds for refusal. */
struct change {
    struct change *next, *prev;
    char path[PMAX], tmp[PMAX], old[PMAX];
    unsigned attr;
    int had, deletion, prepared, saved, published;
};

static struct change *first_change, *last_change;
static unsigned change_count;

static int marker_claim(const char *path);

static struct change *plan_change(const char *path, int deletion)
{
    struct change *c, *other;
    unsigned error;
    char extension[5], full[PMAX];

    if (!*path || truename(path, full))
        return NULL;
    if (marker_claim(full)) {
        warn("winhid ownership marker protects %s", full);  /* DRAFT */
        return NULL;
    }
    for (c = first_change; c; c = c->next)
        if (!stricmp(c->path, full))
            return NULL;
    c = calloc(1, sizeof(*c));
    if (!c)
        return NULL;
    strcpy(c->path, full);
    c->deletion = deletion;
    error = _dos_getfileattr(full, &c->attr);
    if (error && error != 2 && error != 3)
        goto bad;
    c->had = !error;
    if (c->had && (c->attr & (_A_RDONLY | _A_SUBDIR)))
        goto bad;
    if (change_count >= 256)
        goto bad;
    sprintf(extension, "S%02X", change_count);
    if (with_ext(c->tmp, full, extension))
        goto bad;
    extension[0] = 'R';
    if (with_ext(c->old, full, extension) || present(c->tmp) || present(c->old) ||
        !stricmp(c->tmp, full) || !stricmp(c->old, full))
        goto bad;
    for (other = first_change; other; other = other->next)
        if (!stricmp(other->tmp, full) || !stricmp(other->old, full) ||
            !stricmp(other->tmp, c->tmp) || !stricmp(other->old, c->old) ||
            !stricmp(other->path, c->tmp) || !stricmp(other->path, c->old))
            goto bad;
    c->prev = last_change;
    if (last_change)
        last_change->next = c;
    else
        first_change = c;
    last_change = c;
    change_count++;
    return c;
bad:
    printf("  Cannot stage changes to %s\n", full);  /* DRAFT */
    free(c);
    return NULL;
}


static int plan_open(const char *path, IMAGE *out)
{
    struct change *c = plan_change(path, 0);
    if (!c)
        return -1;
    out->fd = open(c->tmp, O_RDWR | O_BINARY | O_CREAT | O_EXCL, S_IREAD | S_IWRITE);
    if (out->fd < 0) {
        printf("  Cannot stage %s\n", path);  /* DRAFT */
        return -1;
    }
    out->opened = c->prepared = 1;
    return 0;
}

static struct change *planned_change(const char *path)
{
    struct change *c;
    for (c = first_change; c; c = c->next)
        if (!stricmp(c->path, path))
            return c;
    return NULL;
}

static int plan_delete(const char *path)
{
    char full[PMAX];
    struct change *c;

    if (truename(path, full))
        return -1;
    c = planned_change(full);
    if (c)
        return c->deletion ? 0 : -1;
    return present(full) && !plan_change(full, 1) ? -1 : 0;
}

static int plan_copy_image(IMAGE *input, const char *path)
{
    IMAGE output = {0};
    unsigned date, time;
    int bad = plan_open(path, &output) || !image_transfer(&output, input, 0, input->size);
    if (!bad && !_dos_getftime(input->fd, &date, &time))
        _dos_setftime(output.fd, date, time);
    bad |= image_free(&output);
    return bad ? -1 : 0;
}

static int plan_copy(const char *src, const char *dst)
{
    char from[PMAX], to[PMAX];
    IMAGE input = {0};
    int bad;

    if (truename(src, from) || truename(dst, to) || image_load(&input, from))
        return -1;
    bad = stricmp(from, to) && plan_copy_image(&input, to);
    bad |= image_free(&input);
    return bad ? -1 : 0;
}

/* Keep the first editable text image as .WNP. */
static int plan_text(TEXT *t, const char *path)
{
    IMAGE data = {0};
    char bak[PMAX], prev[PMAX];
    int i;

    if (with_ext(bak, path, BAKEXT) || with_ext(prev, path, "~IN") || present(prev))
        return -1;
    if ((exists(path) && !exists(bak) && plan_copy(path, bak)) || plan_open(path, &data))
        return -1;
    for (i = 0; i < t->n && !data.error; i++) {
        image_write(t->l[i], strlen(t->l[i]), &data);
        image_write("\r\n", 2, &data);
    }
    return image_free(&data);
}

static void plan_trim(struct change *last)
{
    while (last_change != last) {
        struct change *c = last_change;
        last_change = c->prev;
        if (c->prepared)
            remove(c->tmp);
        free(c);
        change_count--;
    }
    if (last)
        last->next = NULL;
    else
        first_change = NULL;
}

static void plan_discard(void)
{
    plan_trim(NULL);
}

static int plan_publish(void)
{
    struct change *c, *undo;
    for (c = first_change; c; c = c->next) {
        if (c->had) {
            if (present(c->old) || rename(c->path, c->old))
                goto failed;
            c->saved = 1;
        } else if (present(c->path))
            goto failed;
        if (!c->deletion) {
            if (rename(c->tmp, c->path))
                goto failed;
            c->prepared = 0;
            c->published = 1;
            if (c->had && _dos_setfileattr(c->path, c->attr))
                goto failed;
        }
    }
    for (c = first_change; c; c = c->next)
        if (c->saved && remove(c->old))
            warn("cannot delete the previous file at %s", c->old);  /* DRAFT */
    plan_discard();
    return 0;
failed:
    printf("  Cannot publish %s\n", c->path);  /* DRAFT */
    for (undo = c; undo; undo = undo->prev) {
        if (undo->published && del_file(undo->path))
            warn("cannot remove the replacement at %s", undo->path);  /* DRAFT */
        if (undo->saved && rename(undo->old, undo->path))
            warn("the original was kept at %s", undo->old);  /* DRAFT */
    }
    plan_discard();
    return -1;
}
