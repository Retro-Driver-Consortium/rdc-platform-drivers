#ifndef SETUP_FAKES2_H
#define SETUP_FAKES2_H

#include "s2.h"
#include "fakesio.h"

#define F2_OBJECTS 13u
#define F2_BYTES 160u
#define F2_RECIPE 4096u
#define F2_RECIPES 3u
#define F2_BOOT_ALIASES 8u

typedef struct {
    unsigned char bytes[F2_BYTES];
    unsigned length, present, type, owner_length;
    SU32 attributes;
    SJWord cluster;
    int orphan;
    char owner[16];
} S2FakeObject;

typedef struct {
    unsigned length;
    SJWord generation;
    unsigned char bytes[F2_RECIPE];
} S2FakeRecipe;

typedef struct {
    S2FakeObject file[F2_OBJECTS], registry[F2_OBJECTS];
    S2FakeObject alias[F2_OBJECTS], boot_alias[F2_BOOT_ALIASES];
    SSpan boot_names[F2_BOOT_ALIASES];
    unsigned queued, boot, booted, redetected, worker, original, staged;
    S2FakeRecipe recipe[F2_RECIPES];
} S2FakeDisk;

typedef struct {
    SJWord publication, attempt, baseline, boot;
    SSpan config, choice;
    SBootLine device;
    S2FakeObject image;
} S2FakeDosBoot;

typedef struct {
    FakeSIO s1;
    SIO backend;
    S2FakeDisk working, durable;
    S2Target target;
    SManifest manifest;
    unsigned char target_key[SJ_TARGET_MAX];
    SEntry entry_id;
    unsigned locked, peer, stale, owner_ended, multitask, bridge_lost;
    unsigned write_behind, invalidation_failed, media_lost;
    unsigned foreign_alias, race, race_bank, changes, logs, starts, locks;
    unsigned shared_slot, shared_child, follow_checks, retain_boot;
    unsigned flush_edge, maintenance_boot;
    unsigned boot_rename_edges[F2_BOOT_ALIASES][2];
    S2FakeObject *boot_saved;
    const SChange *deferred_child, *deferred_inverse;
    S2FakeDosBoot dos_boot[SP_BOOT_LINES];
    unsigned dos_boot_count, stale_resident;
    unsigned edges, cut, dead, fault_edge;
    FakeFault fault;
    SJProof live, restored;
} S2Fake;

void s2_fake_boot_files(S2Fake *, const S2BootFiles *);
void s2_fake_init(S2Fake *, S2IO *, SIO *);
void s2_fake_crash(S2Fake *);
int s2_fake_boot(S2Fake *);
void s2_fixture_target(S2Target *);
SSpan s2_text(const char *);
void s2_check(int, unsigned);

void s2_fixture_cut(const S2BootFiles *, S2BootCut, S2BootPath *);

#endif
