/* demo.h — PADn.CTL demo record/playback (batch 64).
 *
 * Retail evidence (0x00409d50 input sample + inline
 * playback, gap recorder 0x00409a90 / flush 0x00409a40,
 * shipped asc/pads/PAD0..9.CTL): file = 16-byte zero
 * header, then 16-byte little-endian records
 * {int32 controller, uint32 buttons, float axis_x,
 * float axis_y}, one per frame, cap 0x7080 records
 * (load buffer 0x70800 bytes).  Playback copies the
 * record into player 1's input fields; the recorder
 * ORs a random/state byte into buttons bits 16..23
 * (seen in shipped files), so only the low button
 * byte is meaningful.  Ours writes clean low-byte
 * buttons (named deviation from that quirk).
 */
#ifndef INCOMING_DEMO_H
#define INCOMING_DEMO_H

#include "vm.h"

#define DEMO_MAX_RECORDS 0x7080

typedef struct {
    int controller;
    unsigned buttons;
    float axis_x, axis_y;
} DemoRecord;

typedef struct {
    DemoRecord *records;
    int count, cap;
    int index;               /* playback cursor */
} Demo;

void demo_init(Demo *d);
void demo_free(Demo *d);
/* Load a PAD file (header skipped).  Returns count or -1. */
int demo_load(Demo *d, const char *path);
/* Save header + records.  Returns 1 on success. */
int demo_save(const Demo *d, const char *path);
/* Append one frame of input (cap DEMO_MAX_RECORDS).
 * Returns 1 if stored. */
int demo_record(Demo *d, const VmInput *in);
/* Next playback frame into *in (buttons masked to low
 * byte).  Returns 1, or 0 at end (input zeroed). */
int demo_play_next(Demo *d, VmInput *in);
void demo_rewind(Demo *d);

#endif
