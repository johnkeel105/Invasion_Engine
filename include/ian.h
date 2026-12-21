/* ian.h — .ian model format (pcobject/) for the Incoming
 * reimplementation.  Clean-room C99 from the retail loader
 * behaviour and the shipped files (docs/IAN.md).
 *
 * File layout (all little-endian, offsets from file start):
 *   +0x00 u32 0, +0x04 u32 0
 *   +0x08 u32 name offset (120 in 845/846 shipped files; one
 *         file carries a leaked in-memory pointer here)
 *   +0x0c f32 stored radius (retail recomputes it at load,
 *         0x0041fb30: max |vertex| after scaling)
 *   +0x10 five 20-byte slots.  Slot 0 is the model; slots 1-3
 *         are LOD copies the loader overwrites from slot 0;
 *         slot 4 (+0x60) describes collision boxes.
 *   Slot: +0x00 u32 flags, +0x04 u16 face count, +0x06 u16
 *         (0xdeaf magic in slot 4 = authored collision boxes
 *         are honoured by retail), +0x08 u16 vertex count,
 *         +0x0a u16 (loader writes the type scale short here),
 *         +0x0c u32 vertex array offset, +0x10 u32 face array
 *         offset.
 *   Name: NUL-terminated at offset 120; face array follows.
 *   Face record, 28 bytes: u16 vertex count (always 3 in
 *         shipped data), u16 material/flags (1/3/5/6/7 seen),
 *         then 3 corners of {u32 vertex index, u32 junk}.
 *   Vertex record, 32 bytes: position xyz, normal xyz, uv.
 *         Model space: x right, y down-positive (negative-up,
 *         as in world position space), z forward.
 *   Collision boxes, 64 bytes each at end of file: two vertex
 *         records whose xyz are opposite box corners
 *         (min <= max componentwise in every shipped box).
 *         Count is slot4 face-count field; the 0xdeaf variant
 *         also stores count*2 in the vertex-count field and
 *         the box array offset in the vertex-offset field.
 *         Retail (0x00420950) only honours boxes when the
 *         0xdeaf magic is present; 0xdead and plain variants
 *         fall back to a single AABB of the render vertices.
 *         We mirror that: authored boxes are parsed and
 *         counted for every variant, effective boxes follow
 *         the retail rule.
 */
#ifndef IAN_H
#define IAN_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double pos[3];
    double normal[3];
    double uv[2];
} IanVertex;

typedef struct {
    int material;            /* face record +2 (1/3/5/6/7) */
    int index[3];
} IanFace;

typedef struct {
    double min[3], max[3];   /* model space, scaled */
} IanBox;

typedef enum {
    IAN_COLLISION_DEAF,      /* 0xdeaf: retail honours boxes */
    IAN_COLLISION_DEAD,      /* 0xdead: boxes present, ignored */
    IAN_COLLISION_PLAIN,     /* no magic: boxes may be present */
    IAN_COLLISION_NONE       /* no box tail (AABB only) */
} IanCollisionKind;

typedef struct {
    char name[64];
    IanVertex *verts;
    int nverts;
    IanFace *faces;
    int nfaces;
    IanBox *boxes;           /* authored boxes (all variants) */
    int nboxes;
    IanCollisionKind collision;
    double stored_radius;    /* header +0x0c, unscaled */
    double radius;           /* max |scaled vertex| (0x0041fb30) */
    double bounds_min[3];    /* render-vertex AABB, scaled */
    double bounds_max[3];
    double scale;
    long file_size;
    long accounted_bytes;    /* header+name+faces+verts+boxes */
    int face_vert_count_bad; /* faces whose count field != 3 */
    int index_bad;           /* corners outside vertex range */
} IanModel;

/* Parse from memory.  scale multiplies vertex positions and box
 * corners (retail loader 0x0041ff30 scales positions only).
 * Returns 1 on success; on failure returns 0 and sets err. */
int ian_parse(const unsigned char *data, long size, double scale,
              IanModel *out, char *err, size_t err_size);
/* Load and parse a file.  Same contract. */
int ian_load_file(const char *path, double scale, IanModel *out,
                  char *err, size_t err_size);
void ian_free(IanModel *model);
/* Effective collision boxes under the retail rule: authored
 * boxes for the 0xdeaf variant, otherwise one AABB.  Writes up
 * to max_boxes, returns the effective count. */
int ian_effective_boxes(const IanModel *model, IanBox *out,
                        int max_boxes);

#ifdef __cplusplus
}
#endif
#endif /* IAN_H */
