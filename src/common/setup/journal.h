#ifndef SETUP_JOURNAL_H
#define SETUP_JOURNAL_H

#include <limits.h>

#if CHAR_BIT != 8
#error The journal requires eight-bit bytes
#endif
#if ULONG_MAX == 0xffffffffUL
typedef unsigned long SJWord;
#elif UINT_MAX == 0xffffffffUL
typedef unsigned int SJWord;
#else
#error The journal requires a 32-bit unsigned type
#endif

#define SJ_MAX_WORD ((SJWord)0xffffffffUL)
#define SJ_BANK_SIZE 4096
#define SJ_SELECTOR_SIZE 32
#define SJ_TARGET_MAX 1024
#define SJ_RECIPE_VERSION 2U

#define SJ_ACTIVE 1U
#define SJ_HANDOFF 2U
#define SJ_MENU 4U
#define SJ_GUARD 8U
#define SJ_TERMINAL 16U
#define SJ_SECOND 32U
#define SJ_RETAINED (SJ_MENU | SJ_GUARD)

typedef enum {
    SJ_OK = 0, SJ_HOLD = 1, SJ_PARTIAL = 2, SJ_PENDING = 4,
    SJ_UNUSED = 8, SJ_RESIDUE, SJ_REFUSED
} SJStatus;

typedef enum {
    SJ_CONTINUE, SJ_START, SJ_RESUME, SJ_VERIFY, SJ_RECOVER
} SRequest;

typedef enum {
    SJ_IDLE, SJ_APPLY, SJ_TRIAL, SJ_REVERSE, SJ_COMMITTED,
    SJ_RESTORED, SJ_CLEANUP, SJ_SETTLED
} SJPhase;

typedef enum {
    SJ_DIR, SJ_BANK, SJ_SELECTOR, SJ_RECIPE
} SJObject;

typedef enum {
    SIO_OK, SIO_MISSING, SIO_SHORT, SIO_UNREADABLE, SIO_FOREIGN
} SIOResult;

typedef enum {
    SJ_BEFORE, SJ_AFTER, SJ_INCOMPLETE, SJ_FOREIGN, SJ_CROSSLINKED
} SJState;

typedef enum {
    SJ_FORWARD, SJ_INVERSE, SJ_DISCARD
} SJDirection;

typedef enum {
    SJ_STAGE, SJ_DEFERRED, SJ_PUBLICATION, SJ_LIVE, SJ_RESTORED_LIVE,
    SJ_RETIRE, SJ_FOLLOW, SJ_KEEP
} SJGate;

typedef enum {
    SJ_BLOCKED, SJ_PROVED, SJ_OWED, SJ_FAILED, SJ_RETAIN
} SJProof;

typedef struct {
    SJWord sequence, generation, recipe_length, recipe_crc;
    unsigned slot, operation, phase, count, cursor, flags, target_length;
    unsigned char target[SJ_TARGET_MAX];
} SCheckpoint;

/* Returned by bind_recipe after validating the sealed representation.
 * Follow-on qualification checks the ordered descriptors and ancestry.
 */
typedef struct {
    SJWord generation, length, crc, handoffs;
    /* Sorted distinct cursors. count denotes the single trial handoff. */
    const unsigned *handoff_cursors;
    /* One command per Apply cursor, with no entry for Trial. */
    const char *const *apply_commands;
    unsigned apply_command_count;
    SJWord parent_generation, parent_length, parent_crc, pre_run_generation;
    unsigned operation, count, cleanup_count, retained;
    /* Type of this follow-on and remaining publications in chain order. */
    unsigned follow_on, publication;
    const char *recover_command;
    const char *trial_command;
    const char *menu_command;
    const char *guard_command;
} SRecipe;

typedef struct {
    unsigned index;
    SJDirection direction;
    const SRecipe *recipe;
} SStep;

typedef struct {
    SJState state;
    SJWord reference;
} SObservation;

typedef struct {
    SJProof proof;
    SJWord reference;
    const char *command; /* Required for an owed handoff. */
    unsigned retained;
} SEvidence;

typedef struct {
    void *ctx;
    const unsigned char *target;
    unsigned target_length;
    unsigned isolated_repair;
    /* Slots name JNL0/JNL1 with REC.DAT and SEL.DAT. A recipe ID names
     * XXXXXXXX.RCP with eight uppercase hex digits for the generation.
     * Recipe ID zero queries whether any recipe exists. Size and read
     * verify durable identity. Size may succeed for unreadable content.
     * Ensure verifies identity before reusing or completing an entry.
     */
    int (*size)(void *, SJObject, SJWord, SJWord *);
    int (*read)(void *, SJObject, SJWord, SJWord, void *, unsigned);
    int (*write)(void *, SJObject, SJWord, SJWord, const void *, unsigned);
    int (*barrier)(void *, SJObject, SJWord);
    int (*namespace_barrier)(void *);
    int (*ensure_pair_dir)(void *, unsigned);
    int (*ensure_slot_object)(void *, unsigned, SJObject, unsigned);
    int (*remove)(void *, SJObject, SJWord);
    /* Validate sealed descriptors and all parent and retained references.
     * Qualify each recorded worker, entry and selector against the canonical
     * target and operation. The journal checks the verb and sealed bytes.
     * Report foreign effects with their evidence via inspect and SJ_FOREIGN.
     */
    int (*bind_recipe)(void *, const SCheckpoint *, const SRecipe **);
    int (*inspect)(void *, const SStep *, SObservation *);
    int (*change)(void *, const SStep *);
    int (*effect_barrier)(void *, const SStep *);
    /* Stage flushes and verifies staging, original and pre-run references.
     * Keep checks exact retained state and names all dependent retained
     * items. Follow checks the current obligation and the proposed child.
     * Restored live proof checks the restored provider against the sealed
     * pre-run pairing when one was required.
     */
    int (*observe)(void *, SJGate, const SCheckpoint *,
                   const SRecipe *, SEvidence *);
    int (*now)(void *, SJWord *);
} SIO;

typedef struct {
    unsigned char record[SJ_BANK_SIZE];
    SCheckpoint pair[2], scratch, next;
    int slot_state[2], bank_state[2], selector_state[2], bank_valid[2];
    int reversing, attempted;
    SJWord live_sequence, live_generation, attempted_sequence, attempted_crc;
    unsigned attempted_slot;
    const SRecipe *bound_recipe;
    const char *command;
    unsigned retained;
    SJWord evidence;
} SWorkspace;

/* Native admission requires a valid older peer from the selected target. */
int sj_peer_safe(const SWorkspace *, const SCheckpoint *);

/* Zero-initialize workspace at the start of every writer lock. Keep it
 * through retries under that lock. Checkpoints passed to these functions
 * are caller-owned and separate from workspace. Save updates next's
 * sequence and slot. A null prior denotes the first Idle save. Drive
 * admission and retirement through step, which checks the sealed gates.
 * Step reselects under that lock and advances at most one checkpoint,
 * with exceptions for provisioning, predecessor repair and retirement.
 * The caller qualifies worker, entry and target selectors under the lock.
 * Pass the exact invocation for Resume and Verify. Continuation is checked
 * against the sealed cursor command after durable selection.
 */
/* Encode the version 2 handoff header before sealed adapter descriptors.
 * Returns the header size, or zero for invalid input or insufficient space.
 */
unsigned sj_encode_handoffs(const SRecipe *, void *, unsigned capacity);
SJWord sj_crc32(SJWord, const void *, unsigned);
int sj_load(const SIO *, SWorkspace *, SCheckpoint *);
/* Provision Idle only. Use sj_step for transaction transitions. */
int sj_save(const SIO *, SWorkspace *, const SCheckpoint *, SCheckpoint *);
int sj_step(const SIO *, SWorkspace *, SCheckpoint *, const SRecipe *,
            SRequest, const char *command);

#endif
