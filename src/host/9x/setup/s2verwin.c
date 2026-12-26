#include <string.h>
#include "s2.h"

int s2_win_version(const S2IO *io, const S2Path *path, S2Version *out)
{
    const S2VersionAPI *api = io ? io->version_api : 0;
    unsigned length, root_length, offset;
    SU32 size, before, after;
    const unsigned char *root;
    int status;

    memset(out, 0, sizeof(*out));
    if (!api || !path || !api->identity || !api->size || !api->info || !api->root)
        return S2_VERSION_UNREADABLE;
    status = api->identity(io->ctx, path, &before);
    if (status == SIO_MISSING)
        return out->status = S2_VERSION_ABSENT;
    if (status != SIO_OK) {
        out->failure = S2_VERSION_ACCESS;
        return S2_VERSION_UNREADABLE;
    }

    /* The shim supplies caller-owned workspace and a checked root offset. */
    size = api->size(io->ctx, path);
    out->failure = S2_VERSION_RESOURCE;
    if (size >= 52 && size <= api->capacity && api->buffer) {
        length = (unsigned)size;
        if (api->info(io->ctx, path, api->buffer, length) == SIO_OK &&
            api->root(io->ctx, api->buffer, length, &offset, &root_length) == SIO_OK &&
            offset <= length && root_length <= length - offset) {
            root = api->buffer + offset;
            if (s2_fixed_version(root, root_length, out) == S2_VERSION_READABLE)
                out->failure = S2_VERSION_NO_FAILURE;
        }
    }
    status = api->identity(io->ctx, path, &after);
    if (status != SIO_OK || before != after) {
        memset(out, 0, sizeof(*out));
        out->failure = status == SIO_OK || status == SIO_MISSING ?
                       S2_VERSION_CHANGED : S2_VERSION_ACCESS;
    }
    return out->status;
}

#ifdef S2_NATIVE_WIN_VERSION
#include <windows.h>

#pragma library("version.lib")

static int version_name(const S2Path *path, char *name)
{
    unsigned n = path->directory.length, tail = path->name.length;
    if (!n || !tail || n >= MAX_PATH - 1 || tail >= MAX_PATH - n - 1 ||
        !path->directory.bytes || !path->name.bytes ||
        memchr(path->directory.bytes, 0, n) || memchr(path->name.bytes, 0, tail) ||
        memchr(path->name.bytes, '\\', tail) || memchr(path->name.bytes, '/', tail) ||
        memchr(path->name.bytes, ':', tail))
        return 0;
    memcpy(name, path->directory.bytes, n);
    if (name[n - 1] != '\\')
        name[n++] = '\\';
    memcpy(name + n, path->name.bytes, tail);
    name[n + tail] = 0;
    return 1;
}

static SU32 win_size(void *ctx, const S2Path *path)
{
    char name[MAX_PATH];
    DWORD unused;
    (void)ctx;
    return version_name(path, name) ? GetFileVersionInfoSizeA(name, &unused) : 0;
}

static int win_info(void *ctx, const S2Path *path, void *data, unsigned n)
{
    char name[MAX_PATH];
    (void)ctx;
    return version_name(path, name) && GetFileVersionInfoA(name, 0, n, data) ?
           SIO_OK : SIO_UNREADABLE;
}

static int win_root(void *ctx, const void *buffer, unsigned n,
                    unsigned *offset, unsigned *length)
{
    LPVOID root;
    unsigned long base = (unsigned long)buffer, found;
    char key[] = "\\";
    (void)ctx;
    if (!VerQueryValueA((LPVOID)buffer, key, &root, length))
        return SIO_UNREADABLE;
    found = (unsigned long)root;
    if (found < base || found - base > n)
        return SIO_UNREADABLE;
    *offset = (unsigned)(found - base);
    return SIO_OK;
}

void s2_native_win_version(S2VersionAPI *api)
{
    api->size = win_size;
    api->info = win_info;
    api->root = win_root;
}
#endif
