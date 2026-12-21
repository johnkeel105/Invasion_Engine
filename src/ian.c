/* ian.c — .ian model parser.  Clean-room from the retail
 * loader anchors (0x0041ff30 load+scale, 0x00420110 LOD load,
 * 0x00420950 collision-box build, 0x0041fb30 radius) and the
 * 846 shipped files; see docs/IAN.md.  Module name is ours.
 * Ghidra pseudocode under docs/ghidra-evidence/ian*.c is
 * analysis evidence only and was not copied. */
#include "ian.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned rd16(const unsigned char *d, long o)
{
    return (unsigned)d[o] | ((unsigned)d[o + 1] << 8);
}

static unsigned long rd32(const unsigned char *d, long o)
{
    return (unsigned long)d[o] | ((unsigned long)d[o + 1] << 8) |
           ((unsigned long)d[o + 2] << 16) |
           ((unsigned long)d[o + 3] << 24);
}

static double rdf32(const unsigned char *d, long o)
{
    unsigned long bits = rd32(d, o);
    float f;
    memcpy(&f, &bits, sizeof f);
    return (double)f;
}

static int fail(char *err, size_t err_size, const char *msg)
{
    if (err && err_size)
        snprintf(err, err_size, "%s", msg);
    return 0;
}

int ian_parse(const unsigned char *data, long size, double scale,
              IanModel *out, char *err, size_t err_size)
{
    long vo, fo;
    int i, c;
    unsigned magic;
    long box_off = -1;
    int nboxes = 0;

    memset(out, 0, sizeof *out);
    out->scale = scale;
    out->file_size = size;
    if (size < 120)
        return fail(err, err_size, "ian: file shorter than header");

    out->stored_radius = rdf32(data, 0x0c);
    out->nfaces = (int)rd16(data, 0x14);
    out->nverts = (int)rd16(data, 0x18);
    vo = (long)rd32(data, 0x1c);
    fo = (long)rd32(data, 0x20);
    if (vo < 0 || vo + (long)out->nverts * 32 > size)
        return fail(err, err_size, "ian: vertex array out of file");
    if (fo < 0 || fo + (long)out->nfaces * 28 > size)
        return fail(err, err_size, "ian: face array out of file");

    /* Name at offset 120 (one shipped file has a leaked pointer
     * in the offset field and floats where the name would be;
     * accept only printable names). */
    out->name[0] = '\0';
    if (size > 120) {
        long end = 120;
        int ok = 1;
        while (end < size && data[end] && end < 120 + 63) {
            if (data[end] < 32 || data[end] >= 127)
                ok = 0;
            end++;
        }
        if (ok && end > 120 && end < size && data[end] == 0) {
            memcpy(out->name, data + 120, (size_t)(end - 120));
            out->name[end - 120] = '\0';
        }
    }

    out->verts = calloc((size_t)(out->nverts ? out->nverts : 1),
                        sizeof(IanVertex));
    out->faces = calloc((size_t)(out->nfaces ? out->nfaces : 1),
                        sizeof(IanFace));
    if (!out->verts || !out->faces) {
        ian_free(out);
        return fail(err, err_size, "ian: out of memory");
    }

    for (i = 0; i < 3; i++) {
        out->bounds_min[i] = 1e30;
        out->bounds_max[i] = -1e30;
    }
    out->radius = 0;
    for (i = 0; i < out->nverts; i++) {
        long o = vo + (long)i * 32;
        IanVertex *v = &out->verts[i];
        double len;
        for (c = 0; c < 3; c++) {
            v->pos[c] = rdf32(data, o + c * 4) * scale;
            v->normal[c] = rdf32(data, o + 12 + c * 4);
            if (v->pos[c] < out->bounds_min[c])
                out->bounds_min[c] = v->pos[c];
            if (v->pos[c] > out->bounds_max[c])
                out->bounds_max[c] = v->pos[c];
        }
        v->uv[0] = rdf32(data, o + 24);
        v->uv[1] = rdf32(data, o + 28);
        len = sqrt(v->pos[0] * v->pos[0] + v->pos[1] * v->pos[1] +
                   v->pos[2] * v->pos[2]);
        if (len > out->radius)
            out->radius = len;
    }
    if (out->nverts == 0)
        for (i = 0; i < 3; i++)
            out->bounds_min[i] = out->bounds_max[i] = 0;

    for (i = 0; i < out->nfaces; i++) {
        long o = fo + (long)i * 28;
        IanFace *f = &out->faces[i];
        if (rd16(data, o) != 3)
            out->face_vert_count_bad++;
        f->material = (int)rd16(data, o + 2);
        for (c = 0; c < 3; c++) {
            f->index[c] = (int)rd32(data, o + 4 + c * 8);
            if (f->index[c] < 0 || f->index[c] >= out->nverts)
                out->index_bad++;
        }
    }

    /* Collision slot at +0x60.  Box tail sits after the vertex
     * array in every shipped file that has one; the 0xdeaf
     * variant also stores its offset at +0x6c. */
    magic = rd16(data, 0x66);
    if (magic == 0xdeaf) {
        out->collision = IAN_COLLISION_DEAF;
        nboxes = (int)rd16(data, 0x64);
        box_off = (long)rd32(data, 0x6c);
    } else {
        long tail = size - (vo + (long)out->nverts * 32);
        int claimed = (int)rd16(data, 0x64);
        if (tail > 0 && tail % 64 == 0 && claimed == tail / 64) {
            nboxes = claimed;
            box_off = vo + (long)out->nverts * 32;
            out->collision = magic == 0xdead ? IAN_COLLISION_DEAD
                                             : IAN_COLLISION_PLAIN;
        } else {
            out->collision = IAN_COLLISION_NONE;
        }
    }
    if (nboxes > 0) {
        if (box_off < 0 || box_off + (long)nboxes * 64 > size) {
            ian_free(out);
            return fail(err, err_size,
                        "ian: collision boxes out of file");
        }
        out->boxes = calloc((size_t)nboxes, sizeof(IanBox));
        if (!out->boxes) {
            ian_free(out);
            return fail(err, err_size, "ian: out of memory");
        }
        out->nboxes = nboxes;
        for (i = 0; i < nboxes; i++) {
            long o = box_off + (long)i * 64;
            for (c = 0; c < 3; c++) {
                double a = rdf32(data, o + c * 4) * scale;
                double b = rdf32(data, o + 32 + c * 4) * scale;
                out->boxes[i].min[c] = a < b ? a : b;
                out->boxes[i].max[c] = a < b ? b : a;
            }
        }
    }

    out->accounted_bytes = 120 + (long)out->nfaces * 28 +
                           (long)out->nverts * 32 +
                           (long)out->nboxes * 64;
    /* Name bytes sit between header and face array. */
    if (fo > 120 && fo < vo)
        out->accounted_bytes += fo - 120;
    return 1;
}

int ian_load_file(const char *path, double scale, IanModel *out,
                  char *err, size_t err_size)
{
    FILE *f = fopen(path, "rb");
    long size;
    unsigned char *buf;
    int ok;
    if (!f) {
        if (err && err_size)
            snprintf(err, err_size, "ian: cannot open %s", path);
        return 0;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)size + 1);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(buf);
        return fail(err, err_size, "ian: read failed");
    }
    fclose(f);
    ok = ian_parse(buf, size, scale, out, err, err_size);
    free(buf);
    return ok;
}

void ian_free(IanModel *model)
{
    free(model->verts);
    free(model->faces);
    free(model->boxes);
    memset(model, 0, sizeof *model);
}

int ian_effective_boxes(const IanModel *model, IanBox *out,
                        int max_boxes)
{
    int i, n;
    if (model->collision == IAN_COLLISION_DEAF &&
        model->nboxes > 0) {
        n = model->nboxes < max_boxes ? model->nboxes : max_boxes;
        for (i = 0; i < n; i++)
            out[i] = model->boxes[i];
        return model->nboxes;
    }
    if (max_boxes > 0) {
        for (i = 0; i < 3; i++) {
            out[0].min[i] = model->bounds_min[i];
            out[0].max[i] = model->bounds_max[i];
        }
    }
    return 1;
}
