#include <stdio.h>
#include <string.h>
#include "fakesio.h"
#include "setupcmd.h"
#include "setupplan.h"

static FakeSIO fake;
static FakeDisk snapshot;
static SIO io;
static SWorkspace work;
static SCheckpoint cp, seed, next;
static unsigned failures, checks;
static const unsigned deferred_first[] = {0};
static const unsigned trial_only[] = {2};
static const unsigned first_and_trial[] = {0, 2};
static const unsigned all_handoffs[] = {0, 1, 2};

static void check(int pass, const char *description)
{
    ++checks;
    if (!pass) {
        ++failures;
        printf("journal: %s\n", description);
    }
}

/* Independent byte fixture encoder using the reflected bit recurrence. */
static SJWord fixture_crc(const unsigned char *p, unsigned length)
{
    SJWord crc = SJ_MAX_WORD;
    unsigned bit;

    while (length--) {
        crc ^= *p++;
        for (bit = 0; bit < 8U; ++bit)
            crc = (crc >> 1) ^ ((crc & 1U) ? 0xedb88320UL : 0);
    }
    return crc ^ SJ_MAX_WORD;
}

static void put(unsigned char *p, SJWord value, unsigned length)
{
    while (length--) {
        *p++ = (unsigned char)value;
        value >>= 8;
    }
}

static void checksum(FakeDisk *disk, unsigned slot, unsigned used)
{
    unsigned char *b = disk->bank[slot];
    unsigned char *s = disk->selector[slot];

    put(b + 28, 0, 4);
    put(b + 28, fixture_crc(b, used), 4);
    memcpy(s + 20, b + 28, 4);
    put(s + 28, fixture_crc(s, 28), 4);
}

void fake_seed(FakeSIO *f, const SCheckpoint *c)
{
    unsigned slot = c->slot;
    unsigned char *b = f->durable.bank[slot];
    unsigned char *s = f->durable.selector[slot];
    unsigned used = 52U + c->target_length;

    memset(b, 0, SJ_BANK_SIZE);
    memset(s, 0, SJ_SELECTOR_SIZE);
    memcpy(b, "PSJR\1\0\40\0", 8);
    put(b + 8, used, 4);
    put(b + 12, c->sequence, 4);
    put(b + 16, slot, 4);
    put(b + 20, c->generation, 4);
    put(b + 24, used - 32U, 4);
    b[32] = (unsigned char)c->operation;
    b[33] = (unsigned char)c->phase;
    put(b + 34, c->count, 2);
    put(b + 36, c->cursor, 2);
    put(b + 38, c->flags, 2);
    put(b + 40, c->recipe_length, 4);
    put(b + 44, c->recipe_crc, 4);
    put(b + 48, c->target_length, 2);
    memcpy(b + 52, c->target, c->target_length);
    memcpy(s, "PSJS\1\0\40\0", 8);
    put(s + 8, c->sequence, 4);
    put(s + 12, slot, 4);
    put(s + 16, used, 4);
    checksum(&f->durable, slot, used);
    f->durable.dir[slot] = 1;
    f->durable.size[slot][0] = SJ_BANK_SIZE;
    f->durable.size[slot][1] = SJ_SELECTOR_SIZE;
    f->working = f->durable;
}

static const char *const old_apply[] = {
    "PLATINST.EXE /W:C:\\WINDOWS /BOOT:C: /RESUME",
    "PLATINST.EXE /W:C:\\WINDOWS /BOOT:C: /RESUME"
};

/* Rebuild the seeded checkpoints when a fixture declares new handoffs. */
static void fixture_handoffs(void)
{
    SRecipe *r = &fake.recipe[0];
    unsigned i;
    unsigned char *b;

    if (r->handoffs > r->count + 1UL)
        return;
    r->apply_commands = old_apply;
    r->apply_command_count = (unsigned)r->handoffs;
    if (r->handoffs && r->handoff_cursors[r->handoffs - 1] == r->count)
        --r->apply_command_count;
    if (!fake_encode(&fake, 0)) {
        check(0, "seeded handoff recipe fits fake capacity");
        return;
    }
    if (seed.generation == r->generation) {
        seed.recipe_length = r->length;
        seed.recipe_crc = r->crc;
    }
    for (i = 0; i < 2; ++i) {
        b = fake.durable.bank[i];
        if (!memcmp(b, "PSJR", 4) && b[32]) {
            put(b + 40, r->length, 4);
            put(b + 44, r->crc, 4);
            checksum(&fake.durable, i, 52U + seed.target_length);
        }
    }
    fake.working = fake.durable;
}

static void init(void)
{
    fake_init(&fake, &io);
    memset(&work, 0, sizeof(work));
    memset(&cp, 0, sizeof(cp));
    memset(&seed, 0, sizeof(seed));
    seed.target_length = io.target_length;
    memcpy(seed.target, io.target, io.target_length);
}

static void transaction(unsigned phase, unsigned op, unsigned cursor,
                        unsigned flags)
{
    init();
    fake_recipe(&fake, 0, 0x12345678UL, op, 2);
    fake_seal(&fake, 0);
    seed.sequence = 0x10001UL;
    seed.generation = fake.recipe[0].generation;
    seed.operation = op;
    seed.phase = phase;
    seed.count = fake.recipe[0].count;
    seed.cursor = cursor;
    seed.flags = flags;
    seed.recipe_length = fake.recipe[0].length;
    seed.recipe_crc = fake.recipe[0].crc;
    fake_seed(&fake, &seed);
}

static void prior(unsigned phase, unsigned cursor, unsigned flags)
{
    next = seed;
    next.slot = 1U - seed.slot;
    --next.sequence;
    next.phase = phase;
    next.cursor = cursor;
    next.flags = flags;
    fake_seed(&fake, &next);
}

static int step(const SRecipe *recipe, SRequest request)
{
    const char *command = request == SJ_VERIFY ? fake.recipe[0].trial_command :
                          request == SJ_RESUME ? old_apply[0] : 0;

    return sj_step(&io, &work, &cp, recipe, request, command);
}

static int load(void)
{
    return sj_load(&io, &work, &cp);
}

static void reopen(void)
{
    fake_crash(&fake);
    memset(&work, 0, sizeof(work));
    memset(&cp, 0, sizeof(cp));
}

static void layouts(void)
{
    static const unsigned offsets16[] = {4, 6, 34, 36, 38, 48, 50};
    static const unsigned offsets32[] = {8, 16, 24, 40};
    static const unsigned sel16[] = {4, 6};
    static const unsigned sel32[] = {12, 16, 24};
    unsigned i, used;
    int status;

    check(sj_crc32(0, "123456789", 9) == 0xcbf43926UL, "CRC known answer");
    check(sj_crc32(sj_crc32(0, "1234", 4), "56789", 5) ==
          0xcbf43926UL, "streamed CRC");
    transaction(SJ_APPLY, 1, 1, SJ_ACTIVE);
    status = load();
    check(status == SJ_OK && cp.sequence == seed.sequence &&
          cp.generation == seed.generation && cp.recipe_crc == seed.recipe_crc &&
          cp.cursor == 1 && cp.flags == SJ_ACTIVE, "golden active record");
    printf("golden %d %08lX %08lX %08lX %u %u\n", status,
           (unsigned long)cp.sequence, (unsigned long)cp.generation,
           (unsigned long)cp.recipe_crc, cp.cursor, cp.flags);
    used = 52U + seed.target_length;
    for (i = 0; i < sizeof(offsets16)/sizeof(offsets16[0]); ++i) {
        fake_seed(&fake, &seed);
        put(fake.durable.bank[0] + offsets16[i], 0x8000UL, 2);
        checksum(&fake.durable, 0, used);
        check(load() == SJ_HOLD, "record high 16-bit field rejected");
    }
    for (i = 0; i < sizeof(offsets32)/sizeof(offsets32[0]); ++i) {
        fake_seed(&fake, &seed);
        put(fake.durable.bank[0] + offsets32[i], 0x10000UL, 4);
        checksum(&fake.durable, 0, used);
        check(load() == SJ_HOLD, "record high 32-bit field rejected");
    }
    for (i = 0; i < sizeof(sel16)/sizeof(sel16[0]); ++i) {
        fake_seed(&fake, &seed);
        put(fake.durable.selector[0] + sel16[i], 0x8000UL, 2);
        put(fake.durable.selector[0] + 28,
            fixture_crc(fake.durable.selector[0], 28), 4);
        check(load() == SJ_HOLD, "selector high 16-bit field rejected");
    }
    for (i = 0; i < sizeof(sel32)/sizeof(sel32[0]); ++i) {
        fake_seed(&fake, &seed);
        put(fake.durable.selector[0] + sel32[i], 0x10000UL, 4);
        put(fake.durable.selector[0] + 28,
            fixture_crc(fake.durable.selector[0], 28), 4);
        check(load() == SJ_HOLD, "selector high 32-bit field rejected");
    }
    fake_seed(&fake, &seed);
    fake.durable.bank[0][4095] = 1;
    check(load() == SJ_HOLD, "bank padding checked");
    fake_seed(&fake, &seed);
    next = seed;
    next.slot = 1;
    fake_seed(&fake, &next);
    check(load() == SJ_HOLD, "equal sequences hold");
    fake.durable.selector[1][28] ^= 1;
    check(load() == SJ_OK && cp.slot == 0, "torn selector falls back");
    fake_seed(&fake, &next);
    fake.durable.bank[1][0] ^= 1;
    check(load() == SJ_OK && cp.slot == 0, "torn bank header falls back");
    fake_seed(&fake, &next);
    fake.unreadable[1][0] = 1;
    check(load() == SJ_OK && cp.slot == 0, "unreadable bank falls back");
    fake.unreadable[0][1] = 1;
    check(load() == SJ_HOLD, "two unreadable slots hold");
}

static void provision(void)
{
    unsigned cut, edges, bank_at, selector_at, object, fault;
    static const FakeFault tears[] = {F_PREFIX, F_MIXED};
    int status;

    init();
    check(load() == SJ_UNUSED, "empty journal");
    fake.edges = 0;
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.sequence == 2 &&
          cp.phase == SJ_IDLE && cp.slot == 1 && fake.writes == 4,
          "provision two Idle pairs");
    edges = fake.edges;
    bank_at = fake.first_bank_edge;
    selector_at = fake.first_selector_edge;
    for (cut = 1; cut <= edges; ++cut) {
        init();
        fake.cut = cut;
        (void)step(0, SJ_CONTINUE);
        reopen();
        status = load();
        check((status == SJ_UNUSED ||
               (status == SJ_OK && cp.phase == SJ_IDLE)) &&
              fake.mutations == 0, "provisioning cut has no intent");
        check(step(0, SJ_CONTINUE) == SJ_OK && cp.sequence == 2,
              "finish Idle provisioning under new lock");
    }
    for (object = 0; object < 2U; ++object) {
        for (fault = 0; fault < sizeof(tears) / sizeof(tears[0]); ++fault) {
            init();
            fake.fault = tears[fault];
            fake.fault_edge = object ? selector_at : bank_at;
            check(step(0, SJ_CONTINUE) == SJ_PARTIAL, "torn first Idle write");
            reopen();
            check(load() == SJ_UNUSED &&
                  step(0, SJ_CONTINUE) == SJ_OK && cp.sequence == 2,
                  "torn first Idle write retries provisioning");
        }
    }
}

static void reserve(void)
{
    init();
    fake_recipe(&fake, 0, 1, 1, 2);
    seed.sequence = SJ_MAX_WORD - 15;
    fake_seed(&fake, &seed);
    prior(SJ_IDLE, 0, 0);
    check(step(&fake.recipe[0], SJ_START) == SJ_OK &&
          cp.phase == SJ_APPLY && cp.sequence == SJ_MAX_WORD - 14 &&
          fake.stages == 1, "exact reserve with zero handoffs");

    init();
    fake_recipe(&fake, 0, 1, 1, 2);
    seed.sequence = SJ_MAX_WORD - 14;
    fake_seed(&fake, &seed);
    prior(SJ_IDLE, 0, 0);
    check(step(&fake.recipe[0], SJ_START) == SJ_REFUSED &&
          !fake.stages && !fake.writes, "reserve refusal precedes staging");
    seed.sequence = SJ_MAX_WORD;
    fake_seed(&fake, &seed);
    cp = seed;
    next = seed;
    check(sj_save(&io, &work, &cp, &next) == SJ_REFUSED &&
          !fake.writes, "sequence cannot wrap");
}

static void admission_boundary(void)
{
    init();
    fake_recipe(&fake, 0, 1, 1, 2);
    fake_seal(&fake, 0);
    seed.sequence = 0xfffffffdUL;
    fake_seed(&fake, &seed);
    prior(SJ_IDLE, 0, 0);
    check(step(&fake.recipe[0], SJ_START) == SJ_REFUSED &&
          cp.phase == SJ_IDLE && cp.sequence == seed.sequence &&
          !fake.stages && !fake.writes, "two-step intent needs reserve before staging");
    next = seed;
    next.phase = SJ_APPLY;
    next.generation = next.operation = 1;
    next.count = 2;
    next.recipe_length = fake.recipe[0].length;
    next.recipe_crc = fake.recipe[0].crc;
    check(sj_save(&io, &work, &cp, &next) == SJ_HOLD && !fake.writes,
          "raw save cannot admit intent at the sequence limit");
}

static void torn_commit_fixture(void)
{
    transaction(SJ_TRIAL, 1, 2, 0);
    next = seed;
    next.slot = 1;
    ++next.sequence;
    next.phase = SJ_COMMITTED;
    fake_seed(&fake, &next);
    fake.durable.bank[1][0] ^= 1;
    reopen();
}

static void torn_commit(void)
{
    torn_commit_fixture();
    check(load() == SJ_OK && cp.phase == SJ_TRIAL && work.command &&
          !strcmp(work.command, fake.recipe[0].recover_command),
          "torn commit selects trial with recovery command");
    check(sj_save(&io, &work, &cp, &next) == SJ_HOLD && !fake.writes,
          "raw save cannot commit over a torn commit");
    torn_commit_fixture();
    check(step(0, SJ_VERIFY) == SJ_PENDING && cp.phase == SJ_TRIAL &&
          !fake.writes && work.command &&
          !strcmp(work.command, fake.recipe[0].recover_command),
          "explicit Verify holds over a torn commit despite fresh proof");
    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_REVERSE,
          "torn commit permits a durable Reverse checkpoint");
}

static void trial_fallback(void)
{
    unsigned missing;

    for (missing = 0; missing < 4; ++missing) {
        transaction(SJ_TRIAL, 1, 2, 0);
        prior(SJ_APPLY, 2, 0);
        if (missing == 0)
            fake.durable.bank[1][0] ^= 1;
        if (missing == 1)
            fake.unreadable[1][1] = 1;
        if (missing == 2)
            fake.durable.size[1][0] = 0;
        if (missing == 3)
            fake.durable.dir[1] = 0;
        io.isolated_repair = 0;
        reopen();
        check(step(0, SJ_VERIFY) == SJ_PENDING && cp.phase == SJ_TRIAL &&
              work.command && strcmp(work.command, fake.recipe[0].recover_command) == 0 &&
              !fake.mutations && !fake.ensures && !fake.writes,
              "torn Verify successor requires recorded recovery");
        if (missing == 1)
            check(step(0, SJ_RECOVER) == SJ_PENDING && !fake.writes,
                  "recovery waits for a readable selector");
        fake.unreadable[1][1] = 0;
        if (missing < 2)
            check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_REVERSE &&
                  !fake.mutations, "durable reversal precedes inverse");
    }
    transaction(SJ_TRIAL, 1, 2, 0);
    prior(SJ_APPLY, 2, 0);
    check(step(0, SJ_RESUME) == SJ_PENDING && !fake.writes,
          "reopened Resume requires explicit Verify");
    check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_COMMITTED,
          "explicit live Verify commits with two valid slots");
}

static void retirement(void)
{
    unsigned cut, edges, retries;
    int status;

    transaction(SJ_SETTLED, 3, 2, SJ_TERMINAL);
    snapshot = fake.durable;
    check(step(0, SJ_CONTINUE) == SJ_OK &&
          (cp.flags & SJ_SECOND) && fake.deletes == 0,
          "verify second terminal pair before deletion");
    check(step(0, SJ_CONTINUE) == SJ_UNUSED && fake.deletes == 5,
          "ordered retirement empties journal");
    edges = fake.edges;
    for (cut = 1; cut <= edges; ++cut) {
        transaction(SJ_SETTLED, 3, 2, SJ_TERMINAL);
        fake.durable = snapshot;
        reopen();
        fake.cut = cut;
        (void)step(0, SJ_CONTINUE);
        if (!fake.dead)
            (void)step(0, SJ_CONTINUE);
        reopen();
        for (retries = 0; retries < 3; ++retries) {
            status = load();
            if (status == SJ_UNUSED)
                break;
            if (status == SJ_OK || status == SJ_RESIDUE)
                (void)step(0, SJ_CONTINUE);
        }
        check(load() == SJ_UNUSED && !fake.mutations,
              "retirement cut finishes exact deletion suffix");
    }

    transaction(SJ_SETTLED, 3, 2, SJ_TERMINAL);
    io.isolated_repair = 0;
    check(step(0, SJ_CONTINUE) == SJ_PENDING && !fake.ensures &&
          !fake.deletes && fake.durable.recipes, "FAT retirement leaves references");
}


static int legal_fields(unsigned phase, unsigned cursor, unsigned flags)
{
    static const unsigned cursors[] = {0, 7, 4, 7, 4, 1, 5, 5};
    static const unsigned active_phases = (1U << SJ_APPLY) | (1U << SJ_REVERSE);

    if (!(cursors[phase] & (1U << cursor)))
        return 0;
    if ((flags & SJ_ACTIVE) &&
        (!(active_phases & (1U << phase)) || cursor == 2U))
        return 0;
    if ((flags & SJ_HANDOFF) && phase != SJ_TRIAL &&
        !(phase == SJ_APPLY && (flags & SJ_ACTIVE)))
        return 0;
    if (!(flags & SJ_TERMINAL))
        return !(flags & SJ_SECOND);
    return phase == SJ_SETTLED && cursor == 2U && !(flags & SJ_RETAINED);
}

static unsigned char maximum_recipe[32768];
static int (*ordinary_read)(void *, SJObject, SJWord, SJWord, void *, unsigned);

static int read_maximum_recipe(void *ctx, SJObject object, SJWord id, SJWord offset,
                               void *buffer, unsigned length)
{
    if (object != SJ_RECIPE || id != seed.generation)
        return ordinary_read(ctx, object, id, offset, buffer, length);
    if (offset > sizeof(maximum_recipe) || length > sizeof(maximum_recipe) - offset)
        return SIO_SHORT;
    memcpy(buffer, maximum_recipe + (unsigned)offset, length);
    return SIO_OK;
}

static void field_matrix(void)
{
    unsigned phase, cursor, flags, i;
    SJWord crc;
    int status;

    transaction(SJ_SETTLED, 3, 2, 0);
    fake.recipe[0].handoffs = 3;
    fake.recipe[0].handoff_cursors = all_handoffs;
    fixture_handoffs();
    fake.recipe[0].retained = SJ_RETAINED;
    for (phase = SJ_APPLY; phase <= SJ_SETTLED; ++phase) {
        seed.phase = phase;
        for (cursor = 0; cursor <= 2U; ++cursor) {
            seed.cursor = cursor;
            for (flags = 0; flags < 64U; ++flags) {
                seed.flags = flags;
                fake_seed(&fake, &seed);
                status = load();
                check(status == (legal_fields(phase, cursor, flags) ?
                      SJ_OK : SJ_HOLD), "phase, cursor and flag matrix");
            }
        }
    }
    seed.flags = SJ_TERMINAL;
    seed.operation = 1;
    fake.recipe[0].operation = 1;
    fake_seed(&fake, &seed);
    check(load() == SJ_HOLD, "terminal flags require removal");
    seed.flags = 64;
    fake_seed(&fake, &seed);
    check(load() == SJ_HOLD, "unknown flags rejected");
    seed.flags = 0;
    seed.count = 0;
    seed.cursor = 0;
    fake_seed(&fake, &seed);
    check(load() == SJ_HOLD, "empty transaction rejected");

    transaction(SJ_APPLY, 1, 0, 0);
    memcpy(maximum_recipe, fake.recipe_bytes[0], (unsigned)seed.recipe_length);
    for (i = (unsigned)seed.recipe_length; i < sizeof(maximum_recipe); ++i)
        maximum_recipe[i] = (unsigned char)(i ^ (i >> 8));
    crc = sj_crc32(0, maximum_recipe, sizeof(maximum_recipe));
    ordinary_read = io.read;
    io.read = read_maximum_recipe;
    seed.recipe_crc = fake.recipe[0].crc = crc;
    seed.recipe_length = fake.recipe[0].length = 0x8000UL;
    fake_seed(&fake, &seed);
    status = load();
    check(status == SJ_OK && cp.recipe_length == 32768UL &&
          cp.recipe_crc == crc, "recipe maximum streams through fixed buffer");
    printf("golden %d %08lX %08lX\n", status,
           (unsigned long)cp.recipe_length, (unsigned long)cp.recipe_crc);
    ++seed.recipe_length;
    fake.recipe[0].length = seed.recipe_length;
    fake_seed(&fake, &seed);
    check(load() == SJ_HOLD, "oversize recipe rejected");
    seed.recipe_length = 0;
    fake_seed(&fake, &seed);
    check(load() == SJ_HOLD, "empty recipe rejected");

    transaction(SJ_APPLY, 1, 0, 0);
    seed.target[0] = 'D';
    fake_seed(&fake, &seed);
    check(load() == SJ_HOLD, "foreign target holds");
    seed.target[0] = 'C';
    fake_seed(&fake, &seed);
    fake.recipe_bytes[0][8] ^= 1;
    check(load() == SJ_HOLD, "recipe CRC mismatch holds");
    fake.recipe_bytes[0][8] ^= 1;
    fake.durable.recipes = 0;
    check(load() == SJ_HOLD, "active recipe absence holds");

    init();
    seed.sequence = 1;
    seed.generation = 1;
    fake_seed(&fake, &seed);
    check(load() == SJ_HOLD, "Idle generation must be zero");
    seed.generation = 0;
    fake_seed(&fake, &seed);
    fake.durable.selector[0][12] = 1;
    put(fake.durable.selector[0] + 28, fixture_crc(fake.durable.selector[0], 28), 4);
    check(load() == SJ_HOLD, "selector bank index must match physical slot");
}

static void seed_trial(unsigned action)
{
    transaction(SJ_TRIAL, 1, 2, 0);
    prior(SJ_APPLY, 2, 0);
    fake.recipe[0].handoffs = 1;
    fake.recipe[0].handoff_cursors = trial_only;
    fixture_handoffs();
    if (action == 1)
        fake.live = SJ_OWED;
}

static void trial_cuts(void)
{
    static const SRequest requests[] = {SJ_VERIFY, SJ_VERIFY, SJ_RECOVER};
    static const FakeFault faults[] = {F_PREFIX, F_MIXED, F_DIR_TEAR, F_DROP};
    unsigned action, fault, object, at, writes, expected, bank_at, selector_at;
    unsigned bank_barrier, selector_barrier;

    for (action = 0; action < 3U; ++action) {
        seed_trial(action);
        expected = action == 1 ? SJ_PENDING : SJ_OK;
        check(step(0, requests[action]) == (int)expected,
              "untorn trial successor acknowledges");
        bank_at = fake.bank_edge;
        selector_at = fake.selector_edge;
        bank_barrier = fake.bank_barrier;
        selector_barrier = fake.selector_barrier;
        for (fault = 0; fault < sizeof(faults)/sizeof(faults[0]); ++fault) {
            for (object = 0; object < 2U; ++object) {
                seed_trial(action);
                if (faults[fault] == F_DROP)
                    at = object ? selector_barrier : bank_barrier;
                else
                    at = object ? selector_at : bank_at;
                fake.fault = faults[fault];
                fake.fault_edge = at;
                check(step(0, requests[action]) == SJ_PARTIAL &&
                      !fake.mutations && !fake.deletes, "torn trial save stops mutation");
                reopen();
                fake.live = SJ_PROVED;
                writes = fake.writes;
                if (faults[fault] == F_DROP && !object) {
                    check(step(0, SJ_RESUME) == SJ_PENDING &&
                          cp.phase == SJ_TRIAL && fake.writes == writes,
                          "dropped bank flush can leave both old pairs intact");
                    continue;
                }
                check(step(0, SJ_VERIFY) == SJ_PENDING &&
                      cp.phase == SJ_TRIAL && work.command &&
                      !strcmp(work.command, fake.recipe[0].recover_command) &&
                      fake.writes == writes && !fake.mutations && !fake.deletes,
                      "fresh positive proof cannot bypass torn trial successor");
                if (faults[fault] != F_DIR_TEAR)
                    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_REVERSE &&
                          cp.sequence == seed.sequence + 1 && !fake.mutations,
                          "trial retry enters reversal at next sequence");
            }
        }
    }

    seed_trial(2);
    fake.cut = bank_at;
    (void)step(0, SJ_RECOVER);
    fake_crash(&fake);
    check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_REVERSE &&
          !fake.mutations, "decision survives cut before first write under lock");
    seed_trial(2);
    fake.cut = bank_at;
    (void)step(0, SJ_RECOVER);
    reopen();
    check(step(0, SJ_RESUME) == SJ_PENDING && cp.phase == SJ_TRIAL,
          "new lock requires explicit Verify after reversal left no durable trace");

    seed_trial(0);
    fake.live = SJ_OWED;
    check(step(0, SJ_VERIFY) == SJ_PENDING && (cp.flags & SJ_HANDOFF),
          "eligible owed trial is admitted durably");
    writes = fake.writes;
    check(step(0, SJ_VERIFY) == SJ_PENDING && fake.writes == writes,
          "unchanged owed trial consumes no sequence");
    fake.live = SJ_FAILED;
    check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_REVERSE &&
          !fake.mutations, "due failed proof directs reversal");
    seed_trial(0);
    fake.publication = SJ_FAILED;
    check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_REVERSE,
          "publication failure blocks commit");

    seed_trial(0);
    check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_COMMITTED,
          "valid commit selected");
    reopen();
    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_CLEANUP &&
          !fake.mutations, "selected commit governs later recovery request");
}

typedef enum {
    ALT_UNREADABLE,
    ALT_NO_DIR,
    ALT_NO_BANK,
    ALT_NO_SELECTOR,
    ALT_SHORT_BANK,
    ALT_SHORT_SELECTOR,
    ALT_MODES
} AlternateLoss;

static void lose_alternate(AlternateLoss mode)
{
    switch (mode) {
    case ALT_UNREADABLE:
        fake.unreadable[1][0] = 1;
        break;
    case ALT_NO_DIR:
        fake.durable.dir[1] = 0;
        break;
    case ALT_NO_BANK:
        fake.durable.size[1][0] = 0;
        break;
    case ALT_NO_SELECTOR:
        fake.durable.size[1][1] = 0;
        break;
    case ALT_SHORT_BANK:
        fake.durable.size[1][0] = SJ_BANK_SIZE / 2U;
        break;
    case ALT_SHORT_SELECTOR:
        fake.durable.size[1][1] = SJ_SELECTOR_SIZE / 2U;
        break;
    case ALT_MODES:
        break;
    }
    reopen();
}

static void alternate_matrix(unsigned isolated)
{
    static const unsigned phase[] = {
        SJ_APPLY, SJ_APPLY, SJ_APPLY, SJ_APPLY, SJ_APPLY, SJ_TRIAL,
        SJ_TRIAL, SJ_REVERSE, SJ_REVERSE, SJ_REVERSE, SJ_REVERSE
    };
    static const unsigned cursor[] = {0, 0, 0, 1, 2, 2, 2, 2, 1, 1, 0};
    static const unsigned flags[] = {
        0, SJ_ACTIVE, SJ_ACTIVE | SJ_HANDOFF, 0, 0, 0, SJ_HANDOFF,
        0, SJ_ACTIVE, 0, 0
    };
    unsigned i;
    AlternateLoss mode;
    int status;

    for (i = 0; i < sizeof(phase)/sizeof(phase[0]); ++i) {
        for (mode = ALT_UNREADABLE; mode < ALT_MODES; ++mode) {
            transaction(phase[i], 1, cursor[i], flags[i]);
            prior(SJ_APPLY, 0, SJ_ACTIVE);
            fake.recipe[0].handoffs = 2;
            fake.recipe[0].handoff_cursors = first_and_trial;
            fixture_handoffs();
            fake.durable.effects[cursor[i]] = SJ_INCOMPLETE;
            lose_alternate(mode);
            io.isolated_repair = isolated;
            if (mode == ALT_SHORT_BANK)
                check(fake.durable.dir[1] == 1 &&
                      fake.durable.size[1][0] == SJ_BANK_SIZE / 2U &&
                      fake.durable.size[1][1] == SJ_SELECTOR_SIZE,
                      "alternate bank exists at half size");
            if (mode == ALT_SHORT_SELECTOR)
                check(fake.durable.dir[1] == 1 &&
                      fake.durable.size[1][0] == SJ_BANK_SIZE &&
                      fake.durable.size[1][1] == SJ_SELECTOR_SIZE / 2U,
                      "alternate selector exists at half size");

            if (phase[i] == SJ_TRIAL) {
                check(step(0, SJ_VERIFY) == SJ_PENDING &&
                      cp.phase == SJ_TRIAL && work.command &&
                      !strcmp(work.command, fake.recipe[0].recover_command) &&
                      !fake.writes && !fake.ensures && !fake.namespace_changes &&
                      !fake.mutations, "Verify with unavailable alternate holds for reversal");
                status = step(0, SJ_RECOVER);
            } else {
                status = step(0, SJ_RESUME);
            }
            if (isolated && mode >= ALT_NO_BANK) {
                check(status == SJ_OK && cp.phase == SJ_REVERSE &&
                      cp.sequence == seed.sequence + 1 && !(cp.flags & SJ_HANDOFF) &&
                      fake.ensures && fake.writes == 2 && !fake.namespace_changes,
                      "isolated repair reconciles a missing or short alternate object");
                if (phase[i] == SJ_APPLY && cursor[i] < seed.count)
                    check(cp.cursor == cursor[i] && (cp.flags & SJ_ACTIVE) &&
                          !fake.mutations, "Apply fallback records active reversal intent");
                if (phase[i] == SJ_REVERSE && cursor[i] < seed.count)
                    check(cp.cursor == cursor[i] && !(cp.flags & SJ_ACTIVE) &&
                          fake.durable.effects[cursor[i]] == SJ_BEFORE,
                          "Reverse fallback restores the incomplete active step");
            } else {
                check(status == SJ_PENDING && cp.phase == phase[i] &&
                      cp.sequence == seed.sequence && !fake.namespace_changes &&
                      !fake.ensures && !fake.writes && !fake.mutations,
                      "unavailable alternate blocks unsafe phase 1-3 save");
            }
        }
    }
}

static void isolated_alternate(void)
{
    unsigned mode, isolated, i;

    for (isolated = 0; isolated < 2; ++isolated) {
        for (mode = 0; mode < 4; ++mode) {
            transaction(SJ_APPLY, 1, 1, mode < 2 ? SJ_HANDOFF | SJ_ACTIVE : 0);
            fake.recipe[0].handoffs = 2;
            fake.recipe[0].handoff_cursors = all_handoffs + 1;
            fixture_handoffs();
            next = seed;
            next.slot = 1;
            ++next.sequence;
            next.flags = SJ_ACTIVE;
            fake_seed(&fake, &next);
            fake.durable.effects[0] = SJ_AFTER;
            fake.durable.effects[1] = SJ_INCOMPLETE;
            fake.durable.size[1][mode % 2U] =
                mode < 2 ? 0 : (mode == 2 ? 512 : 16);
            reopen();
            io.isolated_repair = isolated;
            if (!isolated) {
                check(step(0, SJ_RESUME) == SJ_PENDING &&
                      cp.phase == SJ_APPLY && !fake.ensures &&
                      !fake.writes && !fake.mutations,
                      "damaged alternate holds without repair isolation");
                continue;
            }
            check(step(0, SJ_RESUME) == SJ_OK && cp.phase == SJ_REVERSE &&
                  cp.cursor == 1 && (cp.flags & SJ_ACTIVE) &&
                  !(cp.flags & SJ_HANDOFF) && !fake.mutations,
                  mode < 2 ? "missing alternate reconciles active step" :
                             "truncated alternate reconciles active step");
            for (i = 0; i < 4; ++i)
                (void)step(0, SJ_RECOVER);
            check(fake.durable.effects[0] == SJ_BEFORE &&
                  fake.durable.effects[1] == SJ_BEFORE &&
                  cp.phase >= SJ_RESTORED,
                  "isolated recovery restores both effects");
        }
    }
}

static void cleanup_tears(void)
{
    unsigned repair_at, settle_sel, settle_flush, i, baseline;
    static const FakeFault faults[] = {F_PREFIX, F_MIXED, F_DROP, F_DIR_TEAR};

    transaction(SJ_CLEANUP, 1, 2, 0);
    fake.recipe[0].cleanup_count = 2;
    prior(SJ_COMMITTED, 2, 0);
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_SETTLED &&
          fake.writes == 2 && fake.mutations == 2, "cleanup saves one successor");
    baseline = fake.mutations;
    check(step(0, SJ_CONTINUE) == SJ_OK && fake.mutations == baseline &&
          fake.writes == 2, "settled retry is idempotent");

    transaction(SJ_CLEANUP, 1, 2, 0);
    fake.recipe[0].cleanup_count = 2;
    prior(SJ_COMMITTED, 2, 0);
    fake.durable.bank[1][0] ^= 1;
    fake.durable.cleanup[0] = fake.durable.cleanup[1] = SJ_AFTER;
    reopen();
    check(step(0, SJ_CONTINUE) == SJ_OK && fake.writes == 4,
          "repair writes predecessor and successor");
    repair_at = fake.first_bank_edge;
    settle_sel = fake.selector_edge;
    settle_flush = fake.selector_barrier;

    transaction(SJ_CLEANUP, 1, 2, 0);
    fake.recipe[0].cleanup_count = 2;
    prior(SJ_COMMITTED, 2, 0);
    fake.durable.bank[1][0] ^= 1;
    fake.durable.bank[1][33] ^= 1;
    fake.durable.cleanup[0] = fake.durable.cleanup[1] = SJ_AFTER;
    for (i = 0; i < sizeof(faults)/sizeof(faults[0]); ++i) {
        reopen();
        fake.fault = F_PREFIX;
        fake.fault_edge = repair_at;
        fake.mutations = 0;
        check(step(0, SJ_CONTINUE) == SJ_PARTIAL && !fake.mutations &&
              fake.first_bank_sequence == seed.sequence - 1,
              "torn predecessor repair prevents cleanup and uses s-1");
        reopen();
        fake.cut = repair_at + 1U;
        check(step(0, SJ_CONTINUE) == SJ_PARTIAL && !fake.mutations,
              "second cut during predecessor repair also prevents cleanup");
        reopen();
        check(load() == SJ_OK && cp.sequence == seed.sequence,
              "repair leaves Cleanup selected at s");
        fake.edges = 0;
        fake.fault = faults[i];
        if (faults[i] == F_DROP)
            fake.fault_edge = settle_flush;
        else
            fake.fault_edge = settle_sel;
        check(step(0, SJ_CONTINUE) == SJ_PARTIAL,
              "repeated phase 7 tear after predecessor repair");
        reopen();
        check(load() == SJ_OK && cp.sequence == seed.sequence &&
              cp.phase == SJ_CLEANUP,
              "repeated phase 7 tear consumes no sequence");
    }
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_SETTLED &&
          cp.sequence == seed.sequence + 1 && !fake.mutations,
          "phase 7 settles at s+1 after faults stop");

    transaction(SJ_CLEANUP, 1, 2, 0);
    fake.recipe[0].cleanup_count = 1;
    prior(SJ_TRIAL, 2, 0);
    check(step(0, SJ_CONTINUE) == SJ_HOLD && !fake.mutations && !fake.writes,
          "valid but different predecessor blocks cleanup");
}


static void terminal_first(unsigned missing)
{
    transaction(SJ_SETTLED, 3, 2, SJ_TERMINAL);
    prior(SJ_SETTLED, 2, 0);
    if (missing & 1U)
        fake.durable.size[1][0] = 0;
    if (missing & 2U)
        fake.durable.size[1][1] = 0;
    if (missing & 4U)
        fake.durable.dir[1] = 0;
    reopen();
}

static void wrong_terminal_predecessor(void)
{
    transaction(SJ_SETTLED, 3, 2, SJ_TERMINAL | SJ_SECOND);
    prior(SJ_SETTLED, 2, 0);
    check(load() == SJ_HOLD && step(0, SJ_CONTINUE) == SJ_HOLD &&
          !fake.deletes && !fake.writes,
          "second terminal checkpoint requires a first terminal predecessor");
}

static void terminal_repair(void)
{
    static const unsigned absent[] = {1, 2, 3, 7};
    unsigned i, cut, max_cut, dir_edge, ensure_edge, flush_edge;
    int status;

    for (i = 0; i < sizeof(absent)/sizeof(absent[0]); ++i) {
        terminal_first(absent[i]);
        snapshot = fake.durable;
        check(step(0, SJ_CONTINUE) == SJ_OK && cp.flags == (SJ_TERMINAL | SJ_SECOND) &&
              cp.sequence == seed.sequence + 1 && fake.deletes == 0,
              "isolated repair validates second terminal checkpoint");
        max_cut = fake.edges;
        dir_edge = fake.dir_edge;
        ensure_edge = fake.ensure_edge;
        flush_edge = fake.namespace_edge;
        for (cut = 1; cut <= max_cut; ++cut) {
            terminal_first(absent[i]);
            fake.cut = cut;
            (void)step(0, SJ_CONTINUE);
            reopen();
            status = load();
            check(status == SJ_OK && cp.phase == SJ_SETTLED &&
                  (cp.sequence == seed.sequence || cp.sequence == seed.sequence + 1) &&
                  !memcmp(fake.durable.bank[0], snapshot.bank[0], SJ_BANK_SIZE) &&
                  !memcmp(fake.durable.selector[0], snapshot.selector[0], SJ_SELECTOR_SIZE) &&
                  !fake.deletes && fake.durable.recipes == 1 &&
                  fake.durable.size[0][0] == SJ_BANK_SIZE &&
                  fake.durable.size[0][1] == SJ_SELECTOR_SIZE,
                  "terminal repair cut preserves first pair and recipe");
            if (status == SJ_OK && !(cp.flags & SJ_SECOND)) {
                fake.edges = 0;
                fake.cut = cut;
                (void)step(0, SJ_CONTINUE);
                reopen();
                if (load() == SJ_OK && !(cp.flags & SJ_SECOND))
                    check(step(0, SJ_CONTINUE) == SJ_OK &&
                          cp.sequence == seed.sequence + 1 && !fake.deletes,
                          "terminal repair survives second cut at same sequence");
            }
        }
        terminal_first(absent[i]);
        fake.fault = F_PREFIX;
        fake.fault_edge = ensure_edge;
        check(step(0, SJ_CONTINUE) == SJ_PARTIAL, "torn terminal file sizing");
        reopen();
        check(step(0, SJ_CONTINUE) == SJ_OK && cp.sequence == seed.sequence + 1 &&
              !fake.deletes, "retry verifies partial terminal file creation");
        if (absent[i] & 4U) {
            terminal_first(absent[i]);
            fake.fault = F_PREFIX;
            fake.fault_edge = dir_edge;
            check(step(0, SJ_CONTINUE) == SJ_PARTIAL, "partial directory creation stops");
            reopen();
            check(step(0, SJ_CONTINUE) == SJ_OK && cp.sequence == seed.sequence + 1,
                  "retry reuses verified terminal directory");
        }
        terminal_first(absent[i]);
        fake.fault = F_DROP;
        fake.fault_edge = flush_edge;
        check(step(0, SJ_CONTINUE) == SJ_PARTIAL && !fake.writes,
              "dropped namespace flush exposed before terminal save");
        terminal_first(absent[i]);
        io.isolated_repair = 0;
        check(step(0, SJ_CONTINUE) == SJ_PENDING && !fake.ensures &&
              !fake.deletes, "unsafe terminal recreation refused before mutation");
    }
    terminal_first(3);
    fake.denied[1][0] = 1;
    check(step(0, SJ_CONTINUE) == SJ_PENDING && !fake.ensures &&
          !fake.deletes, "ambiguous terminal destination holds");

    terminal_first(0);
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.flags == (SJ_TERMINAL | SJ_SECOND),
          "second terminal rewrite of owned objects");
    check(step(0, SJ_CONTINUE) == SJ_UNUSED && fake.deletes == 5 &&
          fake.deletion[0] == SJ_SELECTOR && fake.deletion_id[0] == 0 &&
          fake.deletion[1] == SJ_BANK && fake.deletion_id[1] == 0 &&
          fake.deletion[2] == SJ_RECIPE && fake.deletion_id[2] == seed.generation &&
          fake.deletion[3] == SJ_SELECTOR && fake.deletion_id[3] == 1 &&
          fake.deletion[4] == SJ_BANK && fake.deletion_id[4] == 1,
          "retirement deletion order, including independent terminal residue");
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_IDLE &&
          cp.sequence == 2 && cp.generation == 0, "reinitialize after empty retirement");

    terminal_first(3);
    fake.durable.size[0][1] = 0;
    fake.durable.recipes = 0;
    check(load() == SJ_UNUSED, "terminal-only content without a recipe can provision");
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_IDLE && cp.sequence == 2,
          "terminal content is cleared before Idle provisioning");

    terminal_first(3);
    fake.durable.recipes = 0;
    seed.flags |= SJ_SECOND;
    fake_seed(&fake, &seed);
    fake.durable.size[0][1] = 0;
    check(load() == SJ_RESIDUE, "lone second terminal bank is retirement residue");
    fake.unreadable[0][0] = 1;
    check(step(0, SJ_CONTINUE) == SJ_HOLD && !fake.deletes,
          "unreadable terminal residue holds");
    fake.unreadable[0][0] = 0;
    fake.durable.bank[0][4095] = 1;
    check(load() == SJ_HOLD, "corrupt terminal residue holds");
    seed.target[0] = 'D';
    fake_seed(&fake, &seed);
    fake.durable.size[0][1] = 0;
    check(load() == SJ_HOLD, "foreign terminal residue holds");

    transaction(SJ_APPLY, 1, 0, 0);
    fake.durable.size[0][1] = 0;
    fake.durable.recipes = 0;
    check(step(0, SJ_CONTINUE) == SJ_HOLD && !fake.mutations && !fake.deletes,
          "orphan nonterminal bank cannot authorize replay");
    fake.durable.size[0][0] = 0;
    fake.durable.recipes = 1;
    check(load() == SJ_HOLD, "recipe alone cannot authorize reinitialization");
}

static void follow_fixture(int restored)
{
    transaction(SJ_SETTLED, 1, restored ? 0 : 2, 0);
    prior(SJ_CLEANUP, seed.cursor, 0);
    fake.recipe[0].retained = SJ_RETAINED;
    fake.recipe[0].publication = SJ_RETAINED;
    fake.recipe[0].follow_on = restored ? SJ_MENU : 0;
    if (restored) {
        fake_recipe(&fake, 2, seed.generation - 1, 1, 2);
        fake_seal(&fake, 2);
        fake.recipe[0].parent_generation = fake.recipe[2].generation;
        fake.recipe[0].parent_length = fake.recipe[2].length;
        fake.recipe[0].parent_crc = fake.recipe[2].crc;
        fake.recipe[0].pre_run_generation = fake.recipe[2].generation;
    }
    fake.recipe[0].menu_command = "PLATINST.EXE /W:C:\\WINDOWS /BOOT:C: /RESUME";
    fake.recipe[0].guard_command = "PLATINST.EXE /BOOT:C: /RESUME";
    fake.retention = SJ_RETAINED;
    fake.follow = restored ? SJ_PROVED : SJ_RETAIN;
}

static void child_recipe(unsigned item)
{
    SRecipe *r = &fake.recipe[1];

    fake_recipe(&fake, 1, seed.generation + 1, 2, 2);
    r->follow_on = item;
    r->pre_run_generation = seed.generation;
    r->parent_generation = seed.generation;
    r->parent_length = seed.recipe_length;
    r->parent_crc = seed.recipe_crc;
    r->menu_command = fake.recipe[0].menu_command;
    r->guard_command = fake.recipe[0].guard_command;
}

static unsigned retention_fixture(unsigned variant)
{
    follow_fixture(variant & 1U);
    if (!(variant & 2U))
        return SJ_RETAINED;
    fake.recipe[0].publication = SJ_GUARD;
    fake.recipe[0].follow_on = (variant & 1U) ? SJ_GUARD : 0;
    fake.retention = SJ_GUARD;
    return SJ_GUARD;
}

static void follow_cuts(void)
{
    unsigned i, edges, cut, writes, bank_edge, retained;
    const char *command;

    for (i = 0; i < 4U; ++i) {
        retained = retention_fixture(i);
        check(step(0, SJ_CONTINUE) == SJ_OK && cp.flags == retained &&
              work.retained == retained && fake.mutations == 0,
              i < 2U ? "retain menu and dependent guard atomically" :
              "retain guard alone after the menu publication");
        edges = fake.edges;
        for (cut = 1; cut <= edges; ++cut) {
            (void)retention_fixture(i);
            command = (i & 2U) ? fake.recipe[0].guard_command : fake.recipe[0].menu_command;
            fake.cut = cut;
            (void)step(0, SJ_CONTINUE);
            reopen();
            check(load() == SJ_OK && cp.phase == SJ_SETTLED &&
                  (cp.flags == 0 || cp.flags == retained) &&
                  !fake.mutations && !fake.deletes,
                  "retention cuts cannot change boot files");
            writes = fake.writes;
            if (cp.flags == 0) {
                fake.keep = SJ_BLOCKED;
                check(step(0, SJ_CONTINUE) == SJ_PENDING && work.command &&
                      !strcmp(work.command, command) &&
                      fake.writes == writes && !work.retained,
                      "owed command survives until exact retention is proved");
                fake.keep = SJ_PROVED;
            }
            check(step(0, SJ_CONTINUE) == SJ_OK && work.retained == retained &&
                  !work.command && cp.sequence == seed.sequence + 1,
                  "retention retries at same sequence and survives reopen");
        }
    }

    follow_fixture(0);
    fake.follow = SJ_OWED;
    check(step(0, SJ_CONTINUE) == SJ_PENDING && work.command &&
          !strcmp(work.command, fake.recipe[0].menu_command) && !fake.stages,
          "parent settlement leaves exact next publication command");
    child_recipe(SJ_GUARD);
    fake.follow = SJ_PROVED;
    check(step(&fake.recipe[1], SJ_START) == SJ_PENDING && !fake.stages,
          "WIN guard publication cannot precede menu publication");
    fake.recipe[1].follow_on = SJ_MENU;
    check(step(&fake.recipe[1], SJ_START) == SJ_PENDING && !fake.stages,
          "menu follow-on must carry owed WIN guard");
    fake.recipe[1].publication = SJ_GUARD;
    fake.edges = 0;
    check(step(&fake.recipe[1], SJ_START) == SJ_OK && cp.phase == SJ_APPLY &&
          cp.generation == seed.generation + 1 && fake.durable.recipes == 3,
          "menu follow-on starts a separate generation and keeps parent recipe");
    bank_edge = fake.bank_edge;

    follow_fixture(0);
    fake.follow = SJ_PROVED;
    child_recipe(SJ_MENU);
    fake.recipe[1].publication = SJ_GUARD;
    fake.cut = bank_edge;
    (void)step(&fake.recipe[1], SJ_START);
    reopen();
    check(step(0, SJ_RESUME) == SJ_PENDING && cp.generation == seed.generation &&
          work.command && !strcmp(work.command, fake.recipe[0].menu_command) &&
          !fake.mutations, "cut between parent and follow-on intent keeps command owed");

    follow_fixture(0);
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.flags == SJ_RETAINED,
          "retention durable before successor");
    fake_recipe(&fake, 1, seed.generation + 1, 2, 2);
    fake.recipe[1].retained = SJ_RETAINED;
    check(step(&fake.recipe[1], SJ_START) == SJ_OK && cp.flags == SJ_RETAINED &&
          cp.generation == seed.generation + 1, "successor carries retention flags");
    reopen();
    check(load() == SJ_OK && cp.flags == SJ_RETAINED && fake.durable.recipes == 3,
          "successor reopen retains sealed documentation references");
}

static void active_fixture(void)
{
    transaction(SJ_APPLY, 1, 0, SJ_ACTIVE);
    prior(SJ_APPLY, 0, 0);
    work.live_sequence = seed.sequence;
    work.live_generation = seed.generation;
}

static int (*original_size)(void *, SJObject, SJWord, SJWord *);
static unsigned alternate_bank_sizes;

static int lose_destination(void *ctx, SJObject object, SJWord id, SJWord *size)
{
    if (object == SJ_BANK && id == 1 && ++alternate_bank_sizes == 2) {
        fake.durable.size[1][0] = fake.working.size[1][0] = 0;
    }
    return original_size(ctx, object, id, size);
}

static void forward_save_guards(void)
{
    unsigned bank_edge;

    active_fixture();
    check(step(0, SJ_CONTINUE) == SJ_OK, "forward save fault baseline");
    bank_edge = fake.first_bank_edge;
    active_fixture();
    fake.cut = bank_edge;
    check(step(0, SJ_CONTINUE) == SJ_PARTIAL && cp.phase == SJ_APPLY &&
          fake.mutations == 1, "forward effect survives failed cursor save");
    fake_crash(&fake);
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_REVERSE &&
          cp.cursor == 0 && (cp.flags & SJ_ACTIVE) && fake.mutations == 1,
          "unacknowledged forward save reverses under the same lock");

    active_fixture();
    original_size = io.size;
    alternate_bank_sizes = 0;
    io.size = lose_destination;
    io.isolated_repair = 0;
    check(step(0, SJ_CONTINUE) == SJ_PENDING && cp.phase == SJ_APPLY &&
          !fake.durable.size[1][0] && !fake.mutations && !fake.writes &&
          !fake.ensures, "destination must be verified before forward effect");
}

static void effect_cuts(void)
{
    unsigned cut, edge_count, acknowledgment, changes, i;
    int status;

    active_fixture();
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.cursor == 1 &&
          fake.mutations == 1 && fake.durable.effects[0] == SJ_AFTER,
          "active effect is flushed and durably advanced");
    edge_count = fake.edges;
    acknowledgment = fake.selector_barrier + 1U;
    for (cut = 1; cut <= edge_count; ++cut) {
        active_fixture();
        fake.cut = cut;
        (void)step(0, SJ_CONTINUE);
        reopen();
        for (i = 0; i < 9U; ++i) {
            status = load();
            if (status != SJ_OK || cp.phase == SJ_SETTLED)
                break;
            (void)step(0, SJ_RECOVER);
        }
        check(cp.phase == SJ_SETTLED && !cp.cursor &&
              fake.durable.effects[0] == SJ_BEFORE &&
              fake.durable.effects[1] == SJ_BEFORE,
              "single effect edge cut recovers both startup effects within bound");
    }

    active_fixture();
    fake.cut = acknowledgment;
    check(step(0, SJ_CONTINUE) == SJ_PARTIAL, "save can fail after durable publication");
    fake_crash(&fake);
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_APPLY &&
          cp.cursor == 1 && (cp.flags & SJ_ACTIVE) && fake.mutations == 1,
          "same-lock retry accepts already durable transition exactly once");

    active_fixture();
    fake.cut = acknowledgment;
    (void)step(0, SJ_CONTINUE);
    reopen();
    check(step(0, SJ_RESUME) == SJ_OK && cp.phase == SJ_REVERSE &&
          cp.cursor == 1 && fake.mutations == 1,
          "loss of lock reverses an interrupted forward apply");

    active_fixture();
    fake.partial_step = 0;
    check(step(0, SJ_CONTINUE) == SJ_PARTIAL && cp.cursor == 0 &&
          (cp.flags & SJ_ACTIVE) && fake.durable.effects[0] == SJ_INCOMPLETE,
          "recognized partial remains active");
    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_REVERSE,
          "partial effect requires durable Reverse checkpoint");
    fake.foreign_step = 0;
    changes = fake.mutations;
    check(step(0, SJ_RECOVER) == SJ_PENDING && fake.mutations == changes &&
          cp.cursor == 0 && (cp.flags & SJ_ACTIVE), "foreign takeover preserves evidence");
    fake.foreign_step = UINT_MAX;
    check(step(0, SJ_RECOVER) == SJ_OK && !(cp.flags & SJ_ACTIVE) &&
          fake.durable.effects[0] == SJ_BEFORE, "partial inverse restores pre-run state");

    active_fixture();
    fake.pending_step = 0;
    fake.recipe[0].handoffs = 1;
    fake.recipe[0].handoff_cursors = deferred_first;
    fixture_handoffs();
    check(step(0, SJ_CONTINUE) == SJ_PENDING && (cp.flags & SJ_HANDOFF) &&
          cp.cursor == 0, "queue handoff durable with no cursor advancement");
    changes = fake.mutations;
    reopen();
    check(step(0, SJ_RESUME) == SJ_PENDING && (cp.flags & SJ_HANDOFF) &&
          !cp.cursor && fake.mutations == changes,
          "queue admission alone yields stable pending state");
    fake.handoff_ready = 1;
    fake.pending_step = UINT_MAX;
    changes = fake.mutations;
    fake.durable.effects[0] = fake.working.effects[0] = SJ_AFTER;
    check(step(0, SJ_VERIFY) == SJ_PENDING && cp.phase == SJ_APPLY &&
          cp.cursor == 0 && (cp.flags & SJ_HANDOFF) &&
          fake.mutations == changes, "Verify cannot consume maintenance handoff");

    check(step(0, SJ_RESUME) == SJ_OK && !(cp.flags & (SJ_HANDOFF | SJ_ACTIVE)) &&
          cp.cursor == 1 && fake.mutations == changes,
          "fresh effective proof consumes handoff and advances without reapplying");
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_APPLY &&
          cp.cursor == 1 && (cp.flags & SJ_ACTIVE),
          "authorized reboot continues applying under the fresh lock");

    reopen();
    check(load() == SJ_OK && cp.cursor == 1 && !(cp.flags & SJ_HANDOFF),
          "consumed cursor survives reopening");

    init();
    fake_recipe(&fake, 0, 1, 1, 2);
    seed.sequence = 2;
    fake_seed(&fake, &seed);
    prior(SJ_IDLE, 0, 0);
    check(step(&fake.recipe[0], SJ_START) == SJ_OK, "durable intent before effects");
    check(step(0, SJ_CONTINUE) == SJ_OK && (cp.flags & SJ_ACTIVE),
          "active checkpoint precedes first effect");
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.cursor == 1, "first effect advances");
    check(step(0, SJ_CONTINUE) == SJ_OK && (cp.flags & SJ_ACTIVE),
          "active checkpoint precedes second effect");
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.cursor == 2, "second effect advances");
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_TRIAL,
          "separate Verify checkpoint after final cursor save");
    check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_COMMITTED &&
          cp.sequence == 9 && fake.writes == 14 && fake.mutations == 2 &&
          fake.durable.effects[0] == SJ_AFTER && fake.durable.effects[1] == SJ_AFTER,
          "combined DOS and Windows effects commit in one generation");
}


static void idle_seed(SJWord available, SJWord handoffs)
{
    init();
    fake_recipe(&fake, 0, 1, 1, 2);
    fake.recipe[0].handoffs = handoffs;
    fake.recipe[0].handoff_cursors = first_and_trial;
    fixture_handoffs();
    seed.sequence = SJ_MAX_WORD - available;
    fake_seed(&fake, &seed);
    prior(SJ_IDLE, 0, 0);
}

static void unreadable_commit(void)
{
    unsigned object;

    for (object = 0; object < 2U; ++object) {
        seed_trial(0);
        check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_COMMITTED,
              "commit acknowledged before read fault");
        snapshot = fake.durable;
        fake.unreadable[1][object] = 1;
        fake.heal_write = 1;
        reopen();
        check(step(0, SJ_RECOVER) == SJ_PENDING && cp.phase == SJ_TRIAL &&
              !memcmp(&snapshot, &fake.durable, sizeof(snapshot)) &&
              !fake.mutations, "unreadable commit cannot be overwritten");
        fake.unreadable[1][object] = 0;
        reopen();
        check(load() == SJ_OK && cp.phase == SJ_COMMITTED &&
              !fake.mutations, "commit selects after read fault clears");
    }
}

static void unsealed_handoffs(void)
{
    unsigned writes;

    active_fixture();
    fake.pending_step = seed.cursor;
    fake.recipe[0].handoffs = 1;
    fake.recipe[0].handoff_cursors = trial_only;
    fixture_handoffs();
    writes = fake.writes;
    check(step(0, SJ_CONTINUE) == SJ_PARTIAL && fake.writes == writes &&
          !(cp.flags & SJ_HANDOFF), "unlisted deferred handoff cannot be saved");

    seed_trial(1);
    fake.recipe[0].handoff_cursors = deferred_first;
    fixture_handoffs();
    writes = fake.writes;
    check(step(0, SJ_VERIFY) == SJ_HOLD && fake.writes == writes &&
          !work.command && !(cp.flags & SJ_HANDOFF), "unlisted trial handoff holds");

    seed_trial(1);
    fake.recipe[0].handoffs = 0;
    fake.recipe[0].trial_command = 0;
    fixture_handoffs();
    writes = fake.writes;
    check(step(0, SJ_VERIFY) == SJ_HOLD && fake.writes == writes &&
          !work.command && cp.phase == SJ_TRIAL, "owed trial without command holds");
    check(step(0, SJ_VERIFY) == SJ_HOLD && fake.writes == writes &&
          !work.command && !fake.mutations, "unauthorized trial retry preserves evidence");
}

static const char *const cursor_commands[] = {
    "PLATINST.EXE /W:C:\\WINDOWS /BOOT:C: /RESUME",
    "SETUP.EXE /RESUME"
};

static void cursor_fixture(unsigned handoffs)
{
    active_fixture();
    fake.recipe[0].handoff_cursors = all_handoffs;
    fake.recipe[0].handoffs = handoffs;
    fixture_handoffs();
    fake.recipe[0].apply_commands = cursor_commands;
    if (!fake_encode(&fake, 0)) {
        check(0, "cursor handoff recipe fits fake capacity");
        return;
    }
    seed.recipe_crc = fake.recipe[0].crc;
    seed.recipe_length = fake.recipe[0].length;
    fake_seed(&fake, &seed);
    prior(SJ_APPLY, 0, 0);
}

static void cursor_commands_fixture(void)
{
    unsigned char encoded[256];
    unsigned i, writes, mutations, trial_handoff;
    const char *trial;

    for (trial_handoff = 0; trial_handoff < 2U; ++trial_handoff) {
        cursor_fixture(2U + trial_handoff);
        trial = fake.recipe[0].trial_command;
        check(sj_encode_handoffs(&fake.recipe[0], encoded, sizeof(encoded)) ==
              fake.recipe[0].length &&
              !memcmp(encoded, fake.recipe_bytes[0],
                      (unsigned)fake.recipe[0].length) &&
              !sj_encode_handoffs(&fake.recipe[0], encoded,
                                  (unsigned)fake.recipe[0].length - 1U),
              "version 2 encoder matches independent bytes and checks capacity");
        for (i = 0; i < 2U; ++i) {
            fake.pending_step = i;
            fake.handoff_ready = 0;
            check(step(0, SJ_CONTINUE) == SJ_PENDING &&
                  (cp.flags & SJ_HANDOFF) && work.command &&
                  !strcmp(work.command, cursor_commands[i]),
                  "pending Apply publishes the command for its cursor");
            reopen();
            check(load() == SJ_OK && cp.cursor == i && work.command &&
                  !strcmp(work.command, cursor_commands[i]),
                  "fresh Apply reopen publishes the sealed cursor command");
            writes = fake.writes;
            mutations = fake.mutations;
            fake.handoff_ready = 1;
            fake.durable.effects[i] = fake.working.effects[i] = SJ_AFTER;
            check(sj_step(&io, &work, &cp, 0, SJ_RESUME,
                          cursor_commands[1U - i]) == SJ_PENDING &&
                  sj_step(&io, &work, &cp, 0, SJ_VERIFY, trial) == SJ_PENDING &&
                  cp.cursor == i && writes == fake.writes &&
                  mutations == fake.mutations,
                  "wrong cursor and Trial commands cannot consume Apply");
            fake.handoff_ready = 0;
            fake.deferred_command = cursor_commands[1U - i];
            check(sj_step(&io, &work, &cp, 0, SJ_RESUME,
                          cursor_commands[i]) == SJ_PENDING &&
                  cp.cursor == i && writes == fake.writes &&
                  mutations == fake.mutations,
                  "owed deferred evidence cannot consume Apply");
            fake.deferred_command = 0;
            fake.handoff_ready = 1;
            check(sj_step(&io, &work, &cp, 0, SJ_RESUME,
                          cursor_commands[i]) == SJ_OK &&
                  cp.phase == SJ_APPLY && cp.cursor == i + 1U &&
                  !(cp.flags & SJ_HANDOFF) && mutations == fake.mutations,
                  "exact Resume consumes proved Apply without replay");
            check(step(0, SJ_CONTINUE) == SJ_OK &&
                  (i ? cp.phase == SJ_TRIAL : (cp.flags & SJ_ACTIVE) != 0),
                  "fresh lock continues forward after consuming Apply");
        }
        writes = fake.writes;
        check(step(0, SJ_RESUME) == SJ_PENDING && cp.phase == SJ_TRIAL &&
              writes == fake.writes, "real-DOS Resume cannot commit live Trial");
        if (trial_handoff) {
            fake.live = SJ_OWED;
            fake.live_command = cursor_commands[0];
            check(step(0, SJ_CONTINUE) == SJ_HOLD && cp.phase == SJ_TRIAL &&
                  !(cp.flags & SJ_HANDOFF) && !work.command && writes == fake.writes,
                  "Trial rejects a mismatched owed command before saving handoff");
            fake.live_command = 0;
            check(step(0, SJ_CONTINUE) == SJ_PENDING &&
                  (cp.flags & SJ_HANDOFF), "Trial publishes its own handoff");
            writes = fake.writes;
            fake.live = SJ_PROVED;
            check(step(0, SJ_CONTINUE) == SJ_PENDING && cp.phase == SJ_TRIAL &&
                  (cp.flags & SJ_HANDOFF) && writes == fake.writes &&
                  work.command && !strcmp(work.command, trial),
                  "live Trial with saved handoff still requires explicit Verify");
        }
        reopen();
        fake.live = SJ_PROVED;
        writes = fake.writes;
        check(load() == SJ_OK && work.command && !strcmp(work.command, trial) &&
              step(0, SJ_RESUME) == SJ_PENDING && cp.phase == SJ_TRIAL &&
              sj_step(&io, &work, &cp, 0, SJ_VERIFY, cursor_commands[1]) ==
              SJ_PENDING && writes == fake.writes,
              "Trial reopen requires the exact Verify command");
        check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_COMMITTED,
              "exact Verify commits reopened Trial");
    }
}

static void empty_trial_command(void)
{
    unsigned char bytes[64];

    transaction(SJ_TRIAL, 1, 2, 0);
    fake.recipe[0].trial_command = "";
    check(!sj_encode_handoffs(&fake.recipe[0], bytes, sizeof(bytes)),
          "empty Trial command cannot be encoded without a handoff cursor");
    fixture_handoffs();
    prior(SJ_APPLY, 2, 0);
    reopen();
    check(step(0, SJ_VERIFY) == SJ_HOLD && !work.command &&
          !fake.writes && !fake.stages && !fake.mutations,
          "empty Verify cannot authorize a reopened Trial");
}

static void recipe_command_errors(void)
{
    static const unsigned unsorted[] = {1, 0, 2};
    static const unsigned out_of_range[] = {0, 1, 3};
    static const char *const empty[] = {"", "SETUP.EXE /RESUME"};
    static const char *const swapped[] = {"SETUP.EXE /VERIFY", "SETUP.EXE /RESUME"};
    unsigned i;
    SRecipe *r;
    unsigned char *bytes;

    for (i = 0; i < 14U; ++i) {
        cursor_fixture(3);
        r = &fake.recipe[0];
        bytes = fake.recipe_bytes[0];
        switch (i) {
        case 0: bytes[0] = 1; break;
        case 1: bytes[0] = 3; break;
        case 2: bytes[8] = 0; break;
        case 3: --r->length; break;
        case 4: --r->apply_command_count; break;
        case 5: ++r->apply_command_count; break;
        case 6: r->apply_commands = empty; break;
        case 7: r->handoff_cursors = unsorted; break;
        case 8: r->handoff_cursors = out_of_range; break;
        case 9: bytes[8] ^= 1; break;
        case 10: ++bytes[2]; break;
        case 11: r->trial_command = ""; break;
        case 12:
            bytes[14U + strlen(cursor_commands[0]) +
                  strlen(cursor_commands[1])] = 1;
            break;
        case 13:
            r->apply_commands = swapped;
            check(fake_encode(&fake, 0), "swapped-phase recipe fits fake capacity");
            break;
        }
        if (i != 9U)
            r->crc = fixture_crc(bytes, (unsigned)r->length);
        seed.recipe_length = r->length;
        seed.recipe_crc = r->crc;
        fake_seed(&fake, &seed);
        check(load() == SJ_HOLD && !fake.writes && !fake.mutations,
              i == 13U ? "Apply command ending in Verify refuses before writes" :
                         "malformed sealed cursor commands refuse before writes");
    }

    idle_seed(21, 2);
    {
        SRecipe proposed = fake.recipe[0];

        /* Use a different valid command for the single Apply entry. */
        proposed.apply_commands = cursor_commands + 1;
        check(step(&proposed, SJ_START) == SJ_HOLD &&
              !fake.writes && !fake.mutations,
              "different proposed command cannot publish sealed intent");
    }

    cursor_fixture(3);
    fake.pending_step = 0;
    fake.deferred_command = cursor_commands[1];
    check(step(0, SJ_CONTINUE) == SJ_PARTIAL &&
          !(cp.flags & SJ_HANDOFF) && !fake.writes,
          "wrong owed command cannot publish an Apply handoff");
}

static void seed_apply_handoff_cut(unsigned consume)
{
    cursor_fixture(3);
    fake.pending_step = 0;
    if (consume) {
        (void)step(0, SJ_CONTINUE);
        reopen();
        fake.handoff_ready = 1;
        fake.durable.effects[0] = fake.working.effects[0] = SJ_AFTER;
    }
}

static void apply_handoff_cuts(void)
{
    unsigned consume, selector, at[2], writes, mutations;
    SRequest request;

    for (consume = 0; consume < 2U; ++consume) {
        seed_apply_handoff_cut(consume);
        request = consume ? SJ_RESUME : SJ_CONTINUE;
        check(step(0, request) == (consume ? SJ_OK : SJ_PENDING) &&
              cp.cursor == consume &&
              (consume ? !work.command :
               work.command && !strcmp(work.command, cursor_commands[0])),
              consume ? "proved handoff advances without a command echo" :
              "durable handoff publishes its command");
        at[0] = fake.bank_barrier;
        at[1] = fake.selector_barrier;
        for (selector = 0; selector < 2U; ++selector) {
            seed_apply_handoff_cut(consume);
            fake.fault = F_DROP;
            fake.fault_edge = at[selector];
            check(step(0, request) == SJ_PARTIAL,
                  "dropped handoff save does not acknowledge progress");
            check(!work.command, "dropped handoff save publishes no command");
            reopen();
            writes = fake.writes;
            mutations = fake.mutations;
            check(load() == SJ_OK && cp.cursor == 0 &&
                  !!(cp.flags & SJ_HANDOFF) == consume &&
                  fake.writes == writes && fake.mutations == mutations,
                  "torn handoff save selects its predecessor");
            if (consume) {
                check(step(0, SJ_RESUME) == SJ_OK && cp.cursor == 1 &&
                      !(cp.flags & SJ_HANDOFF) && fake.mutations == mutations,
                      "proved effect advances durably after a torn consumption");
                reopen();
                check(load() == SJ_OK && cp.cursor == 1,
                      "reopen selects durable consumption");
            }

        }
    }
}

static void saved_trial_dispatch(void)
{
    SInput input;
    SSpan tokens[4];
    SCommand command;
    SFacts facts;
    SDispatch dispatch;
    const char *p, *end;
    unsigned i;

    seed_trial(1);
    check(step(0, SJ_VERIFY) == SJ_PENDING && (cp.flags & SJ_HANDOFF) &&
          work.command, "trial checkpoint publishes the recorded command");
    p = work.command;
    if (!p)
        return;
    end = strchr(p, ' ');
    check(end && end - p == 12 && !memcmp(p, "PLATINST.EXE", 12),
          "trial command names the installed worker");
    if (!end)
        return;
    memset(&input, 0, sizeof(input));
    input.tokens = tokens;
    p = end + 1;
    while (*p && input.count < sizeof(tokens) / sizeof(tokens[0])) {
        end = strchr(p, ' ');
        if (!end)
            end = p + strlen(p);
        tokens[input.count].bytes = p;
        tokens[input.count++].length = (unsigned)(end - p);
        p = *end ? end + 1 : end;
    }
    if (*p || setup_parse(&input, S_ENTRY_9X_WIN, &command) != S_PARSE_OK) {
        check(0, "stored trial command dispatches through online verification");
        return;
    }
    memset(&facts, 0, sizeof(facts));
    facts.target_matches = facts.plan_admitted = 1;
    facts.keyboard_survives = facts.pointer_survives = 1;
    (void)setup_select(&command, &facts, &dispatch);
    for (i = 0; i < dispatch.count; ++i)
        if (dispatch.actions[i] == S_ACTION_START_WORKER)
            break;
    check(command.continuation == S_VERIFY && dispatch.result == 0 &&
          i < dispatch.count, "stored trial command dispatches through online verification");
}

static void save_transitions(void)
{
    unsigned writes;

    seed_trial(0);
    check(step(0, SJ_VERIFY) == SJ_OK && cp.phase == SJ_COMMITTED,
          "commit checkpoint selected before direct save");
    next = cp;
    next.phase = SJ_TRIAL;
    writes = fake.writes;
    check(sj_save(&io, &work, &cp, &next) == SJ_HOLD && fake.writes == writes,
          "direct save cannot reopen committed generation as a trial");
    check(load() == SJ_OK && cp.phase == SJ_COMMITTED && !fake.mutations,
          "committed checkpoint still selects");
    next = cp;
    next.phase = SJ_CLEANUP;
    next.cursor = 0;
    check(sj_save(&io, &work, &cp, &next) == SJ_HOLD && fake.writes == writes,
          "commit cannot enter cleanup with a restored cursor");

    active_fixture();
    check(load() == SJ_OK, "direct save fixture selects active Apply");
    next = cp;
    ++next.cursor;
    next.flags = 0;
    writes = fake.writes;
    check(sj_save(&io, &work, &cp, &next) == SJ_HOLD &&
          fake.writes == writes && !fake.mutations,
          "raw save cannot advance Apply without its effect");

    init();
    check(sj_save(&io, &work, 0, &seed) == SJ_OK && seed.sequence == 1,
          "raw save can provision the first Idle checkpoint");
    next = seed;
    check(sj_save(&io, &work, &seed, &next) == SJ_OK && load() == SJ_OK &&
          cp.phase == SJ_IDLE && cp.sequence == 2 && !fake.mutations,
          "raw save can provision the second Idle checkpoint");
}

static void read_fallback(void)
{
    unsigned short_edge;

    active_fixture();
    check(load() == SJ_OK, "baseline reads both complete pairs");
    short_edge = fake.bank_read_edge[1];
    fake.edges = 0;
    fake.fault = F_SHORT;
    fake.fault_edge = short_edge;
    check(step(0, SJ_CONTINUE) == SJ_PENDING && cp.phase == SJ_APPLY &&
          !fake.writes && !fake.mutations,
          "short read of a full-size alternate blocks writes");
    active_fixture();
    fake.unreadable[1][0] = 1;
    fake.heal_write = 1;
    check(step(0, SJ_CONTINUE) == SJ_PENDING && cp.phase == SJ_APPLY &&
          !fake.writes && !fake.mutations, "unreadable alternate blocks writes under lock");
    fake.unreadable[1][0] = 0;
    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_REVERSE &&
          (cp.flags & SJ_ACTIVE) && !fake.mutations,
          "readable alternate permits durable entry to reversal");
}

static void stage_and_partial_removal(void)
{
    static const unsigned duplicate_handoffs[] = {0, 0};
    unsigned stage_edge, rename_edge, flush_edge, mutations;

    idle_seed(19, 2);
    check(step(&fake.recipe[0], SJ_START) == SJ_OK && fake.stages == 1,
          "exact reserve includes two advances per bounded handoff");
    stage_edge = fake.stage_edge;
    idle_seed(18, 2);
    check(step(&fake.recipe[0], SJ_START) == SJ_REFUSED && !fake.stages &&
          !fake.writes, "one fewer advance refuses before staging");
    idle_seed(19, 2);
    fake.recipe[0].handoff_cursors = duplicate_handoffs;
    check(step(&fake.recipe[0], SJ_START) == SJ_REFUSED && !fake.stages,
          "duplicate sealed handoff cursors refuse before staging");
    idle_seed(SJ_MAX_WORD - 2, SJ_MAX_WORD);
    check(step(&fake.recipe[0], SJ_START) == SJ_REFUSED && !fake.stages,
          "overflow in handoff reservation refuses before staging");
    idle_seed(19, 2);
    fake.fault = F_DROP;
    fake.fault_edge = stage_edge;
    check(step(&fake.recipe[0], SJ_START) == SJ_HOLD && !fake.writes &&
          !fake.durable.recipes && !fake.mutations,
          "intent cannot publish when staged recipe did not persist");

    active_fixture();
    check(step(0, SJ_CONTINUE) == SJ_OK, "measure durable effect edges");
    rename_edge = fake.change_edge;
    flush_edge = fake.effect_flush_edge;
    active_fixture();
    fake.fault = F_PREFIX;
    fake.fault_edge = rename_edge;
    check(step(0, SJ_CONTINUE) == SJ_PARTIAL &&
          fake.durable.effects[0] == SJ_INCOMPLETE && !cp.cursor,
          "torn rename leaves recognized partial state");
    reopen();
    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_REVERSE &&
          fake.durable.effects[0] == SJ_INCOMPLETE,
          "torn rename has no inverse before durable Reverse");
    check(step(0, SJ_RECOVER) == SJ_OK &&
          fake.durable.effects[0] == SJ_BEFORE && !(cp.flags & SJ_ACTIVE),
          "torn rename reconciles to exact before state");
    active_fixture();
    fake.fault = F_DROP;
    fake.fault_edge = flush_edge;
    check(step(0, SJ_CONTINUE) == SJ_PARTIAL && !cp.cursor && !fake.writes &&
          fake.durable.effects[0] == SJ_BEFORE, "dropped effect flush cannot advance cursor");

    transaction(SJ_APPLY, 3, 0, SJ_ACTIVE);
    prior(SJ_APPLY, 0, 0);
    fake.track_startup = 1;
    fake.durable.startup[0] = fake.durable.pre_run[0][0] = 201;
    fake.durable.startup[1] = fake.durable.pre_run[0][1] = 202;
    fake.durable.original[0] = 0;
    fake.durable.original[1] = 102;
    reopen();
    work.live_sequence = seed.sequence;
    work.live_generation = seed.generation;
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.cursor == 1 &&
          fake.durable.startup[0] == 0 && fake.durable.startup[1] == 202 &&
          fake.durable.original[1] == 102, "removal restores original absence by effect");
    fake.retirement = SJ_PROVED;
    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_REVERSE &&
          !fake.deletes, "partial uninstall cannot retire journal");
    fake.media_absent = 1;
    check(step(0, SJ_RECOVER) == SJ_OK && !cp.cursor &&
          fake.durable.startup[0] == 201 && fake.durable.startup[1] == 202 &&
          fake.durable.original[0] == 0 && fake.durable.original[1] == 102,
          "uninstall inverse restores pre-run bytes and keeps first originals");
    reopen();
    mutations = fake.mutations;
    fake.restored = SJ_OWED;
    check(step(0, SJ_RECOVER) == SJ_PENDING && cp.phase == SJ_REVERSE &&
          !cp.cursor && fake.mutations == mutations,
          "reopening preserves durable restoration progress");
    fake.restored = SJ_PROVED;
    fake.recipe[0].cleanup_count = 2;
    check(step(0, SJ_RECOVER) == SJ_OK && cp.phase == SJ_RESTORED &&
          step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_CLEANUP &&
          step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_SETTLED &&
          !fake.deletes && fake.durable.recipes == 1,
          "restored route cleans up without media and preserves journal");
}


static void checkpoint_golden(void)
{
    static const unsigned char record[] = {
        0x50, 0x53, 0x4a, 0x52, 0x01, 0x00, 0x20, 0x00,
        0x3e, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x78, 0x56, 0x34, 0x12,
        0x1e, 0x00, 0x00, 0x00, 0xc4, 0x83, 0xd1, 0xb5,
        0x01, 0x01, 0x02, 0x00, 0x01, 0x00, 0x01, 0x00,
        0x1a, 0x00, 0x00, 0x00, 0xd0, 0xb4, 0x5e, 0x55,
        0x0a, 0x00, 0x00, 0x00, 0x43, 0x3a, 0x5c, 0x57,
        0x49, 0x4e, 0x44, 0x4f, 0x57, 0x53
    };
    static const unsigned char selector[] = {
        0x50, 0x53, 0x4a, 0x53, 0x01, 0x00, 0x20, 0x00,
        0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x3e, 0x00, 0x00, 0x00, 0xc4, 0x83, 0xd1, 0xb5,
        0x00, 0x00, 0x00, 0x00, 0xdb, 0xa9, 0xbd, 0xd3
    };
    unsigned i;
    int status;

    transaction(SJ_APPLY, 1, 1, SJ_ACTIVE);
    memset(fake.durable.bank[0], 0, SJ_BANK_SIZE);
    memcpy(fake.durable.bank[0], record, sizeof(record));
    memcpy(fake.durable.selector[0], selector, sizeof(selector));
    status = load();
    check(status == SJ_OK && cp.sequence == seed.sequence &&
          cp.generation == seed.generation && cp.cursor == 1 &&
          cp.flags == SJ_ACTIVE, "load literal golden bytes");
    printf("golden %d %08lX %08lX %u %u\n", status,
           (unsigned long)cp.sequence, (unsigned long)cp.generation,
           cp.cursor, cp.flags);

    prior(SJ_APPLY, 1, 0);
    fake.durable.selector[0][0] = 0;
    reopen();
    check(load() == SJ_OK && cp.slot == 1, "fixture selects predecessor");
    work.live_sequence = cp.sequence;
    work.live_generation = cp.generation;
    check(step(0, SJ_CONTINUE) == SJ_OK && cp.phase == SJ_APPLY &&
          cp.cursor == 1 && cp.flags == SJ_ACTIVE && !fake.mutations &&
          !memcmp(record, fake.durable.bank[0], sizeof(record)) &&
          !memcmp(selector, fake.durable.selector[0], sizeof(selector)) &&
          fake.writes == 2, "save reproduces literal golden bytes");
    for (i = sizeof(record); i < SJ_BANK_SIZE && !fake.durable.bank[0][i]; ++i)
        ;
    check(i == SJ_BANK_SIZE, "full bank save zero-pads every unused byte");
}

static void reverse_cleanup_fixture(unsigned phase)
{
    transaction(phase, 2, phase == SJ_REVERSE ? 1U : 0U,
                phase == SJ_REVERSE ? SJ_ACTIVE : 0);
    if (phase == SJ_REVERSE) {
        prior(SJ_APPLY, 1, SJ_ACTIVE);
        fake.durable.effects[0] = SJ_AFTER;
        fake.durable.effects[1] = SJ_INCOMPLETE;
    } else {
        prior(SJ_RESTORED, 0, 0);
        fake.recipe[0].cleanup_count = 2;
    }
    reopen();
}

static void inverse_cleanup_cuts(void)
{
    static const unsigned phases[] = {SJ_REVERSE, SJ_CLEANUP};
    unsigned p, cut, edges, retry;

    for (p = 0; p < sizeof(phases)/sizeof(phases[0]); ++p) {
        reverse_cleanup_fixture(phases[p]);
        check(step(0, SJ_RECOVER) == SJ_OK, "baseline inverse or cleanup advances");
        edges = fake.edges;
        for (cut = 1; cut <= edges; ++cut) {
            reverse_cleanup_fixture(phases[p]);
            fake.cut = cut;
            (void)step(0, SJ_RECOVER);
            reopen();
            fake.cut = cut;
            (void)step(0, SJ_RECOVER);
            reopen();
            for (retry = 0; retry < 7U; ++retry) {
                if (load() != SJ_OK || cp.phase == SJ_SETTLED)
                    break;
                (void)step(0, SJ_RECOVER);
            }
            check(cp.phase == SJ_SETTLED && !cp.cursor &&
                  fake.durable.effects[0] == SJ_BEFORE &&
                  fake.durable.effects[1] == SJ_BEFORE &&
                  (p == 0 || (fake.durable.cleanup[0] == SJ_AFTER &&
                              fake.durable.cleanup[1] == SJ_AFTER)) &&
                  fake.durable.recipes == 1 && !fake.deletes,
                  "second inverse or cleanup cut preserves bounded recovery");
        }
    }
}

int pairing_preflight_fixture(const SPlan *plan, const SManifest *manifest,
                              const SInventory *inv, SPlanStatus expected)
{
    int status;

    init();
    fake_recipe(&fake, 0, 1, plan->operation, plan->effect_count);
    status = sp_start(plan, manifest, inv, &io, &work, &cp, &fake.recipe[0]);
    if (expected == SP_OK)
        return status == SJ_OK && step(0, SJ_CONTINUE) == SJ_OK &&
               step(0, SJ_CONTINUE) == SJ_OK && fake.stages == 1 &&
               fake.writes && fake.mutations == 1 &&
               fake.durable.effects[0] == SJ_AFTER;
    return status == SJ_REFUSED && !fake.stages && !fake.writes &&
           !fake.ensures && !fake.namespace_changes && !fake.mutations &&
           fake.durable.effects[0] == SJ_BEFORE;
}

static void fake_recipe_capacity(void)
{
    static char oversized[252];
    unsigned char byte = 0;
    SJWord generation = 1;

    init();
    fake_recipe(&fake, 0, generation, S_UPGRADE, 1);
    memset(oversized, 'X', sizeof(oversized) - 1U);
    fake.recipe[0].trial_command = oversized;
    fake.recipe_bytes[1][0] = 0xa5;
    check(!fake_encode(&fake, 0) && !fake.recipe[0].length &&
          fake.recipe_bytes[1][0] == 0xa5,
          "257-byte recipe fails encoding within fake capacity");
    oversized[sizeof(oversized) - 2U] = 0;
    check(fake_encode(&fake, 0) && fake.recipe[0].length == 256U,
          "256-byte recipe fits fake capacity");
    fake.recipe[0].length = 257;
    fake_seal(&fake, 0);
    fake.recipe_bytes[0][0] = 0xff;
    check(io.read(io.ctx, SJ_RECIPE, generation, 256, &byte, 1) == SIO_SHORT &&
          !byte, "recipe read past fake capacity cannot wrap");
}

int journal_fixtures(void)
{
    layouts();
    provision();
    reserve();
    admission_boundary();
    torn_commit();
    trial_fallback();
    retirement();
    field_matrix();
    trial_cuts();
    alternate_matrix(0);
    alternate_matrix(1);
    isolated_alternate();
    cleanup_tears();
    terminal_repair();
    wrong_terminal_predecessor();
    follow_cuts();
    effect_cuts();
    forward_save_guards();
    unreadable_commit();
    unsealed_handoffs();
    cursor_commands_fixture();
    empty_trial_command();
    recipe_command_errors();
    fake_recipe_capacity();
    apply_handoff_cuts();
    saved_trial_dispatch();
    save_transitions();
    read_fallback();
    stage_and_partial_removal();
    checkpoint_golden();
    inverse_cleanup_cuts();
    printf("journal: %u failed of %u fixtures\n", failures, checks);
    return failures != 0;
}
