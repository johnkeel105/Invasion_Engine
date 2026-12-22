/* snapshot.h — mid-phase snapshot capture/restore (batch 57).
 *
 * Retail phasestart (0x00487510) writes save\store.lev as a
 * raw dump of 0x81a24 bytes of global state starting at
 * 0x0054bd6c; the respawn reload (0x00487770) reads it back
 * over the same range, preserving four fields across the
 * restore (0x0054bd74 dword, 0x0054bd78 short, 0x0054cafc
 * dword, 0x0054cb00 short — the score/lives-class fields),
 * resetting hero hitpoints from the type record, resetting
 * every instruction state to ready except the saved main-pc
 * state, then re-running the pre-snapshot clear, player
 * update, VM walker and frame tail.  Save slots
 * (0x00487b00/0x00487b30) dump 0x81a30 bytes from
 * 0x0054bd60; slot load reads the first dword as the level
 * id, loads that level, then reads the whole dump over the
 * state and rewrites store.lev from it.
 *
 * The dump contains absolute pointers, so our format is our
 * own (named deviation, as batch 12): versioned text,
 * doubles at full %.17g precision, strings hex-encoded,
 * object/task references by id.  Coverage mirrors the
 * retail range as far as our state model goes: objects,
 * instruction/procedure runtime state, task trees with
 * cursors, projectiles/effects/sprites, camera, present
 * and environment state, timers, score/lives, RNG, terrain
 * tile marks.  Not captured: sound-engine voices (app
 * layer), network session, queued presentation events,
 * language tables (reloaded with the level).
 *
 * Restore target must be a freshly loaded VM for the same
 * level (same instruction/procedure counts, validated);
 * callbacks, hooks, types, terrain grids and language
 * tables of the target are preserved.
 */
#ifndef SNAPSHOT_H
#define SNAPSHOT_H

#include "vm.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VM_SNAPSHOT_VERSION 5 /* batch 67: player_score */

/* Capture vm state to path (store.lev / fileN.sav shape:
 * the first lines keep the batch-12 header keys so
 * menu_snapshot_read still reads level/score for the slot
 * census).  Returns 1 on success. */
int vm_snapshot_write(const char *path, const Vm *vm, int level);

/* Header peek without restoring: level id and the
 * instruction/procedure counts the snapshot was taken
 * with.  Any out pointer may be NULL.  Returns 1 when the
 * file is a v2 snapshot. */
int vm_snapshot_peek(const char *path, int *level, int *nins,
                     int *nprocs);

/* Restore a v2 snapshot into a freshly loaded vm for the
 * same level.  Returns 1 on success; on a header/count
 * mismatch returns 0 before mutating the vm.  A corrupt
 * body may leave the vm partially restored (the file is
 * our own format, written by vm_snapshot_write). */
int vm_snapshot_read(const char *path, Vm *vm, int *level_out);

#ifdef __cplusplus
}
#endif
#endif /* SNAPSHOT_H */
