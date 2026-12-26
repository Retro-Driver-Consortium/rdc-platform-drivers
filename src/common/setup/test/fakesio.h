#ifndef SETUP_FAKESIO_H
#define SETUP_FAKESIO_H

#include "journal.h"

#define FAKE_RECIPES 4

typedef struct {
    unsigned char bank[2][SJ_BANK_SIZE];
    unsigned char selector[2][SJ_SELECTOR_SIZE];
    unsigned size[2][2];
    unsigned dir[2], recipes;
    unsigned effects[256], cleanup[8];
    unsigned startup[2], original[2], pre_run[FAKE_RECIPES][2];
} FakeDisk;

typedef enum {
    F_NORMAL, F_PREFIX, F_MIXED, F_DROP, F_DIR_TEAR, F_SHORT
} FakeFault;

typedef struct {
    FakeDisk working, durable;
    SRecipe recipe[FAKE_RECIPES];
    unsigned char recipe_bytes[FAKE_RECIPES][256];
    unsigned char unreadable[2][2], denied[2][2], bad_dir[2];
    unsigned edges, cut, dead, fault_edge, writes, mutations, deletes;
    unsigned ensures, stages, inspections, namespace_changes;
    unsigned bank_edge, selector_edge, bank_barrier, selector_barrier;
    unsigned first_bank_edge, first_selector_edge;
    SJWord first_bank_sequence;
    unsigned dir_edge, ensure_edge, stage_edge, change_edge, namespace_edge;
    SJObject deletion[5];
    SJWord deletion_id[5];
    const char *deferred_command, *live_command;
    unsigned pending_step, handoff_ready, foreign_step, partial_step;
    unsigned retention, heal_write, track_startup, media_absent;
    unsigned effect_flush_edge, bank_read_edge[2];
    FakeFault fault;
    SJProof publication, live, restored, retirement, follow, keep;
} FakeSIO;

extern const unsigned char fake_target[];
void fake_init(FakeSIO *, SIO *);
void fake_crash(FakeSIO *);
void fake_recipe(FakeSIO *, unsigned, SJWord, unsigned, unsigned);
void fake_seed(FakeSIO *, const SCheckpoint *);
int fake_encode(FakeSIO *, unsigned);
void fake_seal(FakeSIO *, unsigned);

#endif
