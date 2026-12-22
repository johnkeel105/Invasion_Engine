/* demo.c — PADn.CTL record/playback (batch 64).
 * Format evidenced in include/demo.h.  Clean-room. */
#include "demo.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void demo_init(Demo *d)
{
    memset(d, 0, sizeof *d);
}

void demo_free(Demo *d)
{
    free(d->records);
    demo_init(d);
}

void demo_rewind(Demo *d)
{
    d->index = 0;
}

static int demo_reserve(Demo *d, int want)
{
    DemoRecord *nr;
    if (want <= d->cap)
        return 1;
    nr = realloc(d->records,
                 (size_t)want * sizeof *nr);
    if (!nr)
        return 0;
    d->records = nr;
    d->cap = want;
    return 1;
}

int demo_load(Demo *d, const char *path)
{
    FILE *f = fopen(path, "rb");
    long size;
    int n, i;
    if (!f)
        return -1;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 16) {
        fclose(f);
        return -1;
    }
    n = (int)((size - 16) / 16);
    if (n > DEMO_MAX_RECORDS) /* retail: fatal */
        n = DEMO_MAX_RECORDS;
    demo_free(d);
    if (!demo_reserve(d, n > 0 ? n : 1)) {
        fclose(f);
        return -1;
    }
    fseek(f, 16, SEEK_SET); /* zero header */
    for (i = 0; i < n; i++) {
        unsigned char b[16];
        DemoRecord *r = &d->records[i];
        if (fread(b, 1, 16, f) != 16)
            break;
        memcpy(&r->controller, b, 4);
        memcpy(&r->buttons, b + 4, 4);
        memcpy(&r->axis_x, b + 8, 4);
        memcpy(&r->axis_y, b + 12, 4);
    }
    fclose(f);
    d->count = i;
    d->index = 0;
    return d->count;
}

int demo_save(const Demo *d, const char *path)
{
    static const unsigned char header[16] = { 0 };
    FILE *f = fopen(path, "wb");
    int i;
    if (!f)
        return 0;
    fwrite(header, 1, 16, f);
    for (i = 0; i < d->count; i++) {
        const DemoRecord *r = &d->records[i];
        unsigned buttons = r->buttons & 0xffu;
        fwrite(&r->controller, 4, 1, f);
        fwrite(&buttons, 4, 1, f);
        fwrite(&r->axis_x, 4, 1, f);
        fwrite(&r->axis_y, 4, 1, f);
    }
    return fclose(f) == 0;
}

int demo_record(Demo *d, const VmInput *in)
{
    DemoRecord *r;
    if (d->count >= DEMO_MAX_RECORDS)
        return 0;
    if (!demo_reserve(d, d->count + 1))
        return 0;
    r = &d->records[d->count++];
    r->controller = 0;
    r->buttons = in->buttons & 0xffu;
    r->axis_x = (float)in->axis_x;
    r->axis_y = (float)in->axis_y;
    return 1;
}

int demo_play_next(Demo *d, VmInput *in)
{
    const DemoRecord *r;
    memset(in, 0, sizeof *in);
    if (d->index >= d->count)
        return 0;
    r = &d->records[d->index++];
    in->buttons = r->buttons & 0xffu;
    in->axis_x = r->axis_x;
    in->axis_y = r->axis_y;
    return 1;
}
