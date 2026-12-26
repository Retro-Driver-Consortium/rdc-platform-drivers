#ifndef SETUP_S2_H
#define SETUP_S2_H

#include "setupplan.h"
#include "setupres.h"
#include "journal.h"

#define S2_LIMIT 256u
#define S2_DEPENDENCIES 4u
#define S2_CHILDREN 4u
#define S2_TOKENS 24u
#define S2_RAW_MAX 1024u
#define S2_RECIPE_MAX 32768u

#define S2_DEVICE_MAX 95u
#define S2_TAG_BYTES 24u
#define S2_REG_MAX 127u
#define S2_INI_MAX 1023u

typedef enum { S2_MOVE_OFF, S2_MOVE_NORMAL, S2_MOVE_ALL } S2Scope;

typedef struct {
    SU32 opts, opts2;
} S2Bits;

typedef struct {
    /* Exact loader tail endpoints. Before borrows the inherited bytes. */
    SSpan before, after;
    S2Bits bits;
    char bytes[S2_RAW_MAX + 1u], input[S2_RAW_MAX + 1u];
} S2Edit;

typedef struct {
    SEffect effects[2];
    char registry[S2_REG_MAX + 1u], ini[S2_INI_MAX + 1u];
} S2OptionEdits;

typedef struct {
    int i2c, smbus;
    S2Scope relocation;
    SChoice nokbc;
    int device_writable;
    /* Nonzero reserved identity for a new trial, with an exhaustive token
     * inventory. Each inventory entry is an exact sealed 24-byte suffix. */
    SU32 installation, generation;
    int tokens_complete;
    SSpan previous_tag;
    const SSpan *tokens;
    unsigned token_count;
    /* Verify the resolved uppercase basename (including .MOD) for the
     * selected route and qualified loader directory. */
    int (*module)(void *, SSpan);
    void *module_context;
    S2OptionEdits *options;
} S2Policy;

typedef struct {
    SSpan inherited;
    const S2Policy *policy;
    S2Edit *edit;
    SSpan startup; /* Effective startup file. Empty selects CONFIG.SYS. */
    const SState *current; /* Locked startup bytes, also for an unchanged file. */
    SBootLines before, after;
    /* Index in after, or after.count for a publication with no new line. */
    unsigned trial;
    /* Read-only resolution of the exact image before/after Apply, including
     * any staged file replacement. Compare to the selected image identity. */
    int (*image)(void *, const SPlan *, SSpan path, int after, SSpan *);
    void *image_context;
} S2DeviceCheck;

#define S2_LOAD_PNP      1u /* Registry, or available INI on fallback. */
#define S2_LOAD_DEFERRED 2u /* New boot caches INI, then reads registry. */
#define S2_LOAD_INI      4u
#define S2_LOAD_LATE     8u /* Registry with no profile services. */
#define S2_LOAD_CACHED  16u /* This boot already cached a different INI. */

#define S2_WINMOUSE       1u
#define S2_WINUSB_DOS     2u
#define S2_WINUSB_VXD     4u
#define S2_COEXIST_ALL    7u

typedef struct {
    /* Snapshot of a logical option source and its sealed references.
     * A missing effect represents proven absence with no write authority. */
    const SEffect *effect;
    int writable, known;
} S2OptionSource;

typedef struct {
    S2OptionSource registry, ini;
    unsigned standalone, resident;
    S2Bits resident_bits;
    SSpan cached_ini; /* Exact boot-time cache for S2_LOAD_CACHED. */
    /* Present covers live and unprojected routes. File-backed contributions
     * are separate so replacing one file cannot clear another route. */
    unsigned coexist_known, coexist_present, coexist_ini, coexist_hive;
} S2OptionSources;

typedef struct {
    SState options;
    S2Scope scope;
    unsigned coexist;
} S2HivePolicy;

typedef enum { S2_FRESH, S2_ADOPT, S2_REPAIR } S2MoveMode;
typedef enum { S2_INDEPENDENT, S2_REQUIRED, S2_UNCERTAIN } S2Dependency;
typedef enum { S2_ORIGINAL_UNKNOWN, S2_ORIGINAL_RESOURCES,
               S2_ORIGINAL_MOVE_LOG } S2OriginalEvidence;

typedef struct {
    SSpan profile, device;
    unsigned bar;
    S2OriginalEvidence original;
    SU32 original_high, original_low;
    /* All masks use 1u << S2Scope. These are qualified inventory facts
     * for this device, BAR, route and profile. */
    unsigned scopes, free_window, unchanged_move;
    SU32 size, alignment;
} S2Bar;

typedef struct {
    int known, owned, resources_complete;
    S2Scope effective, recorded, requested;
    S2Dependency dependency;
    const S2Bar *bars;
    unsigned count;
} S2MoveRoute;

typedef struct {
    S2MoveMode mode;
    int read_only, me;
    /* Qualified PCI identification and controller/device association.
     * The detector supplies these from the supported driver ID tables. */
    int i2c_controller, i2c_device, smbus_host, smbus_admitted;
    S2MoveRoute dos, win4g;
} S2Resources;

typedef struct {
    S2Scope dos, win4g;
    int i2c_default, smbus_default;
} S2Move;


typedef enum { S2_DOS, S2_EARLY, S2_9X, S2_MIXED } S2Family;

typedef struct {
    S2Family family;
    SMode mode;
    char drive;
    SSpan volume, profile, tree, hives;
    /* Canonical executable path per entry, absent for unavailable entries. */
    SSpan worker[S_ENTRY_NT];
    /* Canonical verified destination when the local Win32 copy is absent. */
    SSpan future_win_worker;
} S2Target;

typedef struct {
    unsigned bus, device, function, bar;
} S2PciBar;

typedef enum { S2_INPUT_8042, S2_INPUT_MAILBOX, S2_INPUT_RING } S2DosRoute;
typedef enum {
    S2_BOOT_BEFORE, S2_BOOT_STARTUP_GAP, S2_BOOT_GUARDED,
    S2_BOOT_CONFIG_GAP, S2_BOOT_AFTER
} S2BootCut;

/* Journal evidence for a verified two-name boot-file rename restriction. */
#define S2_BOOT_CROSSLINKED 0x43524F53UL

typedef struct {
    SSpan config, startup, choice, worker, recovery;
    SSpan config_image, startup_image;
    SU32 config_attributes, startup_attributes;
    /* Independent executable observations in inventory order. */
    const SBootProgram *programs;
    unsigned program_count;
    int keyboard, pointer, prompt, executables, starts_win, bypass, independent;
} S2BootPath;

typedef struct {
    SSpan name, image;
} S2BatchFile;

typedef struct {
    char drive;
    SSpan volume, config, startup, worker, recovery, guard_config;
    /* Exact inventory for names which are not changed by these effects. */
    SSpan fallback_config, fixed_startup, fixed_config;
    SState original_startup, guarded_startup;
    unsigned default_startup_known;
    SState default_startup; /* Unchanged root AUTOEXEC.BAT when separately inventoried. */
    SSpan original_name;
    SU32 config_attributes, fallback_attributes, startup_attributes;
    const S2BatchFile *batches;
    unsigned batch_count;
    const SBootProgram *programs;
    unsigned program_count;
    const SEffect *effects;
    unsigned count;
    unsigned follow_on;
    int freedos, config_present, fdconfig_present, guard, startup_present;
    int committed, committed_only, restore_config_absence;
} S2BootFiles;

typedef struct {
    void *ctx;
    /* Resolve each durable image independently. For a gap the canonical
     * name is absent. Enumerate all choices including bypass in both directions. */
    int (*path)(void *, S2BootCut, SJDirection, unsigned, S2BootPath *);
    unsigned choices[5];
    SSpan old_choice, trial_choice;
    const SSpan *prior_batches;
    unsigned prior_batch_count;
    int bypass;
} S2BootProof;

typedef struct {
    unsigned segment, offset;
    SU32 low, high; /* Qualified physical range, exclusive end. */
} S2ResidentRange;

typedef struct {
    SSpan volume, choice, includes, config, config_image, core, modules;
    SBootLine device;
    SJWord publication, attempt, after_boot;
    SU32 installation, generation;
    SSpan manifest;
    unsigned version, size, optline;
    SU32 flags, caps;
    S2DosRoute route;
    int old_choice, absent;
    const unsigned *invariant_offsets;
    const SSpan *invariants;
    unsigned invariant_count;
} S2BootTrial;

typedef struct {
    SJWord publication, attempt, boot, sequence;
} S2BootStamp;

typedef struct {
    S2BootStamp disk_before, cold_boot, resident, disk_after, modules, consumer;
    SSpan volume, choice, includes, config, config_image, core_before, core_after;
    SSpan image_before, image_after, modules_seen, manifest_seen;
    SBootLine device;
    S2ResidentRange block, loader;
    void *ctx;
    /* The open reader or its caller holds the exact file identity stable
     * for the entire read, including standalone installed-image reads. */
    int (*read)(void *, SU32, void *, unsigned);
    int plat_at, absent;
    S2DosRoute route;
    int keyboard, pointer, delivered, platform_8042, ring_owner;
} S2Evidence;

typedef enum {
    S2_ENH_ABSENT, S2_ENH_UNREADABLE, S2_ENH_INCOMPATIBLE, S2_ENH_PAIRED
} S2EnhancedStatus;

typedef struct {
    SIOResult status;
    const SManifest *manifest;
    SProvider provider;
    int le_version, v86_service, bus_abi;
    SSpan le_image, v86_image, bus_image;
} S2Enhanced;

typedef enum { S2_MOUSE_STOCK, S2_MOUSE_OEM, S2_MOUSE_PLATMOU } S2EarlyMouse;

typedef struct {
    S2EarlyMouse kind;
    SSpan mouse_before, mouse_after, helper_before, helper_after;
    SSpan dos_before, dos_after;
    int compatible, wheel_required, retained;
} S2EarlyRoute;

typedef struct {
    SSpan name, target, owner, expected_owner;
    SState original, current;
} S2EarlyOriginal;

typedef struct {
    const S2BootFiles *files;
    const S2BootProof *proof;
    const S2Enhanced *enhanced;
    SSpan staged_core;
    const SBootResident *residents;
    unsigned resident_count, absent_route;
    SU32 attempt, after_boot;
    SSpan includes_before, includes_after;
    const S2EarlyRoute *early_routes;
    unsigned early_route_count;
    const S2EarlyOriginal *early_originals;
    unsigned early_original_count;
    unsigned dos_major, windows_major;
    int fat, qualified_menu, custom_mode, enhanced_write;
    int early_route_preserved, originals_owned, shared_changed;
    int immutable_stage;
} S2DosInventory;

typedef enum {
    S2_VERSION_UNREADABLE, S2_VERSION_ABSENT, S2_VERSION_READABLE
} S2VersionStatus;

typedef enum {
    S2_VERSION_NO_FAILURE, S2_VERSION_ACCESS, S2_VERSION_RESOURCE, S2_VERSION_CHANGED
} S2VersionFailure;

typedef struct {
    S2VersionFailure failure;
    S2VersionStatus status;
    SU32 ms, ls;
} S2Version;

typedef struct {
    SIOResult status;
    SU32 length;
    void *ctx;
    /* The open reader or its caller holds the exact file identity stable
     * for the entire read, including standalone installed-image reads. */
    int (*read)(void *, SU32, void *, unsigned);
} S2Reader;

typedef struct {
    SSpan directory, name;
} S2Path;

typedef struct {
    unsigned char *buffer;
    unsigned capacity;
    /* Under adapter exclusion, equal tokens certify the same file snapshot. */
    int (*identity)(void *, const S2Path *, SU32 *);
    SU32 (*size)(void *, const S2Path *);
    int (*info)(void *, const S2Path *, void *, unsigned);
    int (*root)(void *, const void *, unsigned, unsigned *, unsigned *);
} S2VersionAPI;

#define S2_PAIR_MODELS 256u
typedef struct {
    SSpan directory, inf_hash;
    const SSpan *models;
    unsigned model_count;
} S2PairSpec;

typedef struct {
    S2Version version;
    unsigned char models[S2_PAIR_MODELS];
    char line[256], chunk[256];
} S2Pair;

typedef enum {
    S2_SERVICE_UNKNOWN, S2_SERVICE_UNREADABLE, S2_SERVICE_IDLE, S2_SERVICE_SERVED
} S2Service;

typedef struct {
    S2Version installed;
    S2Service service;
    int option_b, receiver_transition, receiver_available, stops_pointer;
    int no_served_stop;
    int needs_live, live_pair, live_bus, live_input, live_options;
} S2Input9x;

typedef struct {
    S2Target target;
    SInventory observed;
    SFacts facts;
    const S2Input9x *input9x;
    /* Nonzero token for the exact running provider, boot and live
     * inventory. Never reuse it across a change to that identity. */
    SU32 live_identity;
    S2DeviceCheck *device;
    int freedos;
    const S2DosInventory *dos;
    const S2OptionSources *options;
    const S2Policy *win_policy; /* Resolved I2C and SMBus policy for 9x routes. */
    const S2Resources *resources;
    /* Decode a qualified offline hive endpoint for the resolved target.
     * Success certifies all three fields. Spans borrow immutable storage. */
    int (*hive_policy)(void *, const S2Target *, const SState *, S2HivePolicy *);
    void *hive_context;
    S2OptionEdits *option_workspace;
    const S2PciBar *pci_bar;
    SU32 live_bar; /* Live placement only. Never evidence of the original BAR. */
    const SManifest *manifest;
} S2Inventory;

typedef enum { S2_LIVE_ABSENT, S2_LIVE_PRESENT, S2_LIVE_UNREADABLE } S2LiveStatus;
typedef struct {
    SU32 nonce, target, boot;
} S2BridgeKey;

typedef struct {
    S2LiveStatus vxd, dos;
    SU32 version, capabilities, options, options2;
} S2Live;

#define S2_BRIDGE_BYTES 42u
typedef struct {
    void *ctx;
    S2LiveStatus (*lookup_pm)(void *, unsigned, unsigned, SU32 *);
    int (*call_pm)(void *, const SU32 *, unsigned, SU32 *, SU32 *);
    S2LiveStatus (*resident)(void *, SU32 *, SU32 *);
} S2Probe;

#define S2_RSV_FILES 5u
#define S2_RSV_NONCE_BYTES 16u
typedef struct {
    unsigned char bytes[S2_RSV_NONCE_BYTES];
} S2FileNonce;

typedef struct {
    void *ctx;
    int (*begin)(void *, const S2Target *, S2BridgeKey *);
    SJState (*inspect)(void *);
    /* Write ownership record with exact paths, sealed request, and zeroed
     * fixed reply slot under the scratch lock, outside the installation.
     * Write the supplied per-file nonce as a trailer at creation of each
     * slot, in RSV order, and bind them in the immutable RSV payload.
     * S2PROBE.OWN holds the same sealed key bytes as S2PROBE.REQ. */
    int (*write)(void *, const S2BridgeKey *, const void *, unsigned,
                 const S2FileNonce *);
    /* Fill all requested bytes with fresh OS randomness or fail. */
    int (*random)(void *, void *, unsigned);
    int (*barrier)(void *);
    /* Writer authority is already clear. Close scratch before shared.
     * Failure or uncertainty keeps the reservation pending. The parent
     * keeps the target mutex through end. */
    int (*delegate)(void *);
    /* Verify the distribution probe or exact installed worker, wait for
     * exit; child holds delegated exclusion
     * and publishes the reply durably before returning success.
     * SIO_UNREADABLE means exit is uncertain. Other failure codes certify
     * that no child exists or that the child has exited. */
    int (*launch)(void *, const char *);
    int (*reacquire)(void *);
    /* Fully reselect and revalidate the checkpoint before returning OK. */
    int (*unchanged)(void *, const S2Target *, const S2BridgeKey *);
    int (*reply)(void *, void *, unsigned *);
    int (*cleanup)(void *);
    /* Release partial handles too. The first flag means both locks
     * returned. The second leaves the normal writer handles with Setup. */
    void (*end)(void *, int, int);
    /* Before publication, resolve the exact planned lock path or absence.
     * begin acquires target then shared then scratch and is read-only until
     * write. A continuation already holds the target and shared controls. */
    int (*lock_path)(void *, SSpan *);
    /* Recovery only: require proved end of the old boot, RSV and exact
     * durable namespace. Never consume the orphan reply. */
    int (*recover)(void *);
} S2BridgeIO;

#define S2_RSV_VERSION 3u
#define S2_RSV_MAX 12288u
typedef struct {
    S2BridgeKey key;
    SSpan target, boot, volume, parent, directory, scratch;
    SSpan shared_path, shared_identity, journal;
    /* Identities use the file and directory encodings below. */
    SSpan paths[S2_RSV_FILES], identities[S2_RSV_FILES];
    S2FileNonce nonces[S2_RSV_FILES];
} S2Reservation;

unsigned s2_rsv_encode(const S2Reservation *, unsigned char *, unsigned);
int s2_rsv_decode(const unsigned char *, unsigned, S2Reservation *);

/* Live identities that the parent records and the linked probe compares.
 * A file identity is the LE u32 volume serial and the file index high and
 * low words, followed by the 64-bit creation time of the same handle.
 * A directory identity is the LE
 * u32 volume serial, the 64-bit creation time and the attributes found for
 * the exact absolute directory path. */
#define S2_FILE_TUPLE 12u
#define S2_FILE_IDENTITY 20u
#define S2_DIRECTORY_IDENTITY 16u
void s2_file_identity(unsigned char *, SU32, SU32, SU32, SU32, SU32);
void s2_directory_identity(unsigned char *, SU32, SU32, SU32, SU32);

/* Record both selectors and both banks in slot order. Each pin has an
 * LE u16 length-prefixed absolute 8.3 path, identity and full contents.
 * Empty identity and content record the expected absence of that file.
 * Returns the pin count, or -1 for an incomplete or malformed selection. */
#define S2_RSV_JOURNAL 4u
typedef struct {
    SSpan path, identity, content;
} S2JournalPin;
int s2_rsv_journal(SSpan, S2JournalPin *, unsigned);

typedef enum {
    S2_SCRATCH_REQ, S2_SCRATCH_RPL, S2_SCRATCH_OWN, S2_SCRATCH_LOCK,
    S2_SCRATCH_RSV, S2_SCRATCH_DIRECTORY
} S2ScratchName;

typedef struct {
    void *ctx;
    /* Validate the durable removed prefix and remaining identities under
     * namespace exclusion. At LOCK-absent require the exact RSV-only map.
     * At RSV-absent a fresh parent needs independent empty-directory proof. */
    int (*prefix)(void *, unsigned);
    int (*remove)(void *, S2ScratchName);
    int (*barrier)(void *);
} S2ScratchRetire;

/* The caller holds target and the recorded shared control and proves no
 * child can run. removed is the independently verified durable prefix. */
int s2_scratch_retire(const S2ScratchRetire *, unsigned);

typedef struct {
    void *ctx;
    /* Check immutable RSV, actual cwd and absolute shared name. When
     * locked, repeat the checks and prove exact journal and slot identities. */
    int (*reservation)(void *, const S2BridgeKey *, SSpan, int);
    int (*open_shared)(void *, SSpan);
    int (*open_scratch)(void *);
    int (*read)(void *, unsigned, void *, unsigned);
    int (*write_reply)(void *, const void *, unsigned);
    int (*close_scratch)(void *);
    int (*close_shared)(void *);
} S2BridgeChild;

enum { S2_PROBE_OWN, S2_PROBE_REQ, S2_PROBE_RPL };
int s2_probe_child(const S2BridgeChild *, const S2Probe *, SSpan, SSpan);

int s2_bridge_pack(const S2BridgeKey *, const S2Live *, unsigned char *);
int s2_bridge_unpack(const S2BridgeKey *, const unsigned char *, unsigned, S2Live *);
int s2_bridge_request(const S2BridgeKey *, unsigned char *);
int s2_bridge_request_key(const unsigned char *, unsigned, S2BridgeKey *);
void s2_probe(const S2Probe *, S2Live *);
int s2_bridge(const S2BridgeIO *, const S2Target *, S2Live *);
int s2_bridge_run(const S2BridgeIO *, const S2Target *, S2Live *, int *);
int s2_probe_tail(const unsigned char *, SSpan, char *, unsigned);
int s2_path83(SSpan, int);
int s2_absolute83(SSpan);

typedef struct {
    const SManifest *manifest;
    const SEffect *effects, *cleanup;
    unsigned count, cleanup_count;
    const S2PairSpec *pair9x;
} S2Media;

typedef struct {
    unsigned used;
    SSpan token[S2_TOKENS];
    char bytes[S2_RAW_MAX];
} S2Input;

typedef struct {
    const SIO *journal;
    const S2Target *target;
    unsigned char *bytes;
    unsigned capacity;
    SEffect *effects, *cleanup;
    unsigned effect_capacity, cleanup_capacity;
    SChange *children, *inverse_children;
    unsigned child_capacity;
    char *strings;
    unsigned string_capacity;
    unsigned cursors[S2_LIMIT + 1u];
    const char *commands[S2_LIMIT];
    SSpan *dependencies;
    unsigned dependency_capacity;
    S2Input command_input;
    /* Verify immutable local references, including ancestors at bind. */
    void *ctx;
    int (*references)(void *, const SPlan *, const SRecipe *);
} S2RecipeStore;

typedef struct {
    SSpan volume, chain_hash, file_hash; /* SHA-256 fields as 64 uppercase hex bytes. */
    SU32 parent, sector, length, cluster;
    unsigned offset, attributes;
    int present;
} S2ImageSlot;

int s2_generation_name(char, SJWord, char *);
int s2_image_slot(SSpan, unsigned, S2ImageSlot *);
/* Moves stay in SYSTEM under the selected installation on its volume. */
int s2_image_move(const SEffect *, SSpan, SSpan, SJWord);
int s2_image_sequence(const SPlan *, SJWord);

typedef enum {
    S2_STAGE_RESERVE, S2_STAGE_OWN, S2_STAGE_COPY, S2_STAGE_PREPARE,
    S2_STAGE_INCOMING, S2_STAGE_VERIFY, S2_STAGE_SEAL, S2_STAGE_ADMIT,
    S2_STAGE_RETIRE, S2_STAGE_RECIPE, S2_STAGE_DROP_INCOMING,
    S2_STAGE_DROP_IMAGE, S2_STAGE_DROP_INF, S2_STAGE_DROP_MANIFEST,
    S2_STAGE_DROP_OWN, S2_STAGE_DROP_DIRECTORY, S2_STAGE_DROP_RETIRE,
    S2_STAGE_CLEAR
} S2StageEdge;

typedef struct {
    void *ctx;
    /* Each edge checks the exact generation and reserved identities.
     * Status OK certifies independent readback after all required file
     * and namespace barriers. A drop accepts an already durable absence
     * only with the surviving proof and a verified removal prefix. */
    int (*edge)(void *, S2StageEdge, SJWord, const SPlan *, const SRecipe *);
    /* Prove no inbound reference from either selector/bank or ancestry.
     * Also verify the existing ownership or retirement record. MISSING
     * certifies that there is no reservation and reuse is safe. */
    int (*unreferenced)(void *, SJWord);
    /* Copy only from the three simultaneous source pins. Verify counts,
     * destination closes, barriers and independent readback by identity. */
    int (*copy)(void *, SJWord, const S2Path *, const S2Reader *,
                const S2Reader *, const S2Reader *);
    /* Prepare the incoming sibling from the verified generation pins. */
    int (*incoming)(void *, SJWord, const S2Path *, const S2Reader *,
                    const S2Reader *, const S2Reader *);
} S2StageIO;

int s2_retire_generation(const S2StageIO *, SJWord);
extern const char s2_staging_residue[];

typedef enum { S2_INSTALL_SETUPX = 1, S2_INSTALL_MANUAL } S2InstallRoute;
typedef enum {
    S2_NATIVE_UNKNOWN, S2_NATIVE_UNBOUND, S2_NATIVE_INSTALLED,
    S2_NATIVE_PARTIAL
} S2NativeState;

typedef struct {
    S2InstallRoute route;
    SSpan devnode, section, inf_path; /* Canonical INF-relative InfPath. */
    /* SYSTEM image, installed INF, and edition-qualified PNF. An empty
     * third field in the sealed record denotes expected absence. */
    SSpan hashes[3];
    int pnf_expected_absent; /* Set after decoding the sealed empty field. */
} S2InstallIntent;

typedef struct {
    S2NativeState state;
    SSpan inf_path; /* From the observed devnode's effective InfPath. */
    SSpan hashes[3];
    int pnf_absent; /* Set after checking for the companion at its effective path. */
    int safe, durable, queue_clear, reversible;
    int enum_class, devloader, typed_options;
} S2InstallResult;

typedef struct {
    void *ctx;
    /* Seal the qualified edition route and outputs against recipe bytes
     * before S1 intent. Load revalidates the whole binding under exclusion. */
    int (*seal)(void *, const SPlan *, const SRecipe *, const void *);
    /* Prepare and independently read back the owed native obligation.
     * No installer, copy, binding or activation effects are allowed here. */
    int (*prepare)(void *, const SPlan *, const SRecipe *, const SEffect *);
    int (*load)(void *, const SPlan *, const SCheckpoint *, const char *,
                S2InstallIntent *);
    /* Reconcile actual effects, including deferred or intermediate copies.
     * Identify the installed INF and companion PNF by the observed InfPath
     * in the selected Windows INF tree. Return a non-OK status if their
     * identity, contents or absence cannot be read. */
    int (*observe)(void *, const S2InstallIntent *, S2InstallResult *);
    /* Exact generation readers remain pinned and allow native reads.
     * A successful return certifies completion of all staged-source reads. */
    int (*call)(void *, const S2InstallIntent *, const S2Path *, const S2Reader *,
                const S2Reader *, int *);
    int (*record)(void *, const SCheckpoint *, int);
    void (*message)(void *, const char *);
} S2InstallIO;

typedef enum { S2_INSTALL_HOLD, S2_INSTALL_PROVED, S2_INSTALL_REVERSE } S2InstallDecision;
extern const char s2_installed_wrong[], s2_install_repair[], s2_install_rollback[];

typedef struct {
    void *ctx;
    const SIO *journal;
    int (*resolve)(void *, const SCommand *, S2Target *);
    int (*lock)(void *, const S2Target *);
    void (*unlock)(void *);
    int (*snapshot)(void *, const S2Target *, S2Inventory *);
    int (*pci_config)(void *, const S2PciBar *, unsigned offset, int write, SU32 *);
    int (*query)(void *, const SObject *, SObserved *);
    int (*read_at)(void *, const SObject *, SJWord, void *, unsigned);
    int (*enumerate)(void *, SScope, unsigned, SObserved *);
    /* Classify exact endpoints and their owners, including named children.
     * Report incomplete only for a qualified partial state of this effect.
     */
    int (*read_durable)(void *, const SEffect *, SObservation *);
    int (*replace)(void *, const SEffect *, SJDirection);
    int (*rename)(void *, const SEffect *, SJDirection);
    int (*set_value)(void *, const SEffect *, SJDirection);
    int (*set_attrs)(void *, const SEffect *, SJDirection);
    int (*defer)(void *, const SEffect *, SJDirection);
    int (*flush)(void *, const SEffect *, SJDirection);
    int (*observe)(void *, SJGate, const SCheckpoint *, const SRecipe *,
                   SEvidence *);
    int (*publish)(void *, SJWord, const void *, unsigned);
    int (*references)(void *, const SPlan *, const SRecipe *);
    /* Verify a staged incoming sibling before the preceding rename frees
     * its canonical name. Check exact bytes, attributes, owner and FAT chain. */
    int (*boot_staged)(void *, const SEffect *);
    /* A read-only observation of the next cut on the current namespace. */
    int (*boot_cut)(void *, const SPlan *, const SEffect *, SJDirection);
    /* Read the live image identity of a sealed absolute executable path. */
    int (*boot_program)(void *, SSpan, SSpan *, SU32 *, SU32 *);
    /* Return qualified observations for the bound journal gate. */
    int (*dos_live)(void *, const SPlan *, SJGate, const SCheckpoint *,
                    unsigned, const S2Evidence **);
    int (*open_log)(void *, SSpan);
    /* Qualify the actual image independently of the supplied text. New
     * requests may use a verified distribution entry. Continuations must
     * use the installed worker, including when the original media is gone.
     */
    int (*entry)(void *, SEntry, SSpan, SContinuation);
    const S2VersionAPI *version_api;
    /* Open a manifest member by canonical directory and basename, holding
     * its identity through hashing and reads. Both member opens coexist.
     * Close verifies unchanged and releases that reader's exclusion. */
    int (*pair_open)(void *, const S2Path *, S2Reader *, SSpan *);
    int (*pair_close)(void *, const S2Reader *);
    /* Resolve the generation's owned staged directory under the writer lock. */
    int (*pair_stage)(void *, SJWord, SSpan *);
    /* Pin INV.MAN and its ancestors, verifying the sealed hash, parse,
     * binding policy, and original source. Release via pair_close. */
    int (*pair_manifest)(void *, const SPlan *, SSpan, S2Reader *);
    const S2StageIO *stage;
    const S2InstallIO *install;
    /* Verify exact seals for both live slots, including absent descriptors,
     * at the selected cut under independent DOS namespace exclusion.
     * A null effect checks the complete pre-run publication layout. */
    /* Check the sealed slot and chain at the current endpoint, including
     * completed moves that S1 acknowledges without another rename. */
    int (*image_cut)(void *, const SPlan *, const SEffect *, SJDirection);
    /* Required for 9x dispatch. On absence, render SDispatch.input_refusal. */
    void (*input_message)(void *, const char *);
    /* Obtain confirmation after input_message presents the warning. */
    int (*confirm_input)(void *);
    const S2BridgeIO *bridge;
    /* Qualify the report against exact ownership, independently observed
     * working bus/input and the current target and boot. Read-only. */
    int (*bridge_live)(void *, const S2Inventory *, const S2Live *);
} S2IO;

typedef struct {
    const S2IO *io;
    SIO journal;
    S2Target target, locked_target;
    S2Inventory inventory;
    S2RecipeStore store;
    SPlan bound_plan;
    SRecipe bound_recipe;
    unsigned char identity[SJ_TARGET_MAX], locked_identity[SJ_TARGET_MAX];
    SCheckpoint selected;
    const SPlan *proposed;
    const char *invocation;
    unsigned char *staged_bytes;
    unsigned staged_length;
    S2Input input;
    S2Pair pair;
    S2Live bridge_report;
    SU32 bridge_identity;
    int live_unavailable, input_refused, input_noticed, input_refusal_shown;
    char raw[S2_RAW_MAX + 1u];
    int locked, changed, dirty, awaiting_readback;
    S2EnhancedStatus enhanced_status;
    const char *enhanced_restriction;
    int maintenance_ready, retain_follow, install_prepared, install_proved;
    SEntry entry;
} S2Context;

unsigned s2_get16(const unsigned char *);
SU32 s2_get32(const unsigned char *);
int s2_fixed_version(const unsigned char *, unsigned, S2Version *);
int s2_version_compare(const S2Version *, SU32, SU32);
#ifdef S2_NATIVE_WIN_VERSION
void s2_native_win_version(S2VersionAPI *);
#endif
int s2_win_version(const S2IO *, const S2Path *, S2Version *);
int s2_pair_inf(const S2Reader *, const S2PairSpec *, S2Pair *);
int s2_pair(const S2Media *, const S2IO *, S2Pair *);
int s2_staged_pair(const S2IO *, const SManifest *, const SPlan *, SJWord, S2Pair *);
typedef int (*S2PairUse)(void *, const S2Path *, const S2Reader *, const S2Reader *);
int s2_stage_media(const S2IO *, const S2Media *, const SPlan *, SJWord, S2Pair *);
int s2_use_staged_pair(const S2IO *, const SManifest *, const SPlan *, SJWord,
                       S2Pair *, S2PairUse, void *);
S2InstallDecision s2_install(S2Context *, const SCheckpoint *, const char *, int);
/* Fresh evidence, authorization, and for a forward step live checks and
 * pairing. Every native call requires it for the bind at the cursor. */
int s2_effect_current(S2Context *, const SEffect *, SJDirection);
extern const char s2_outage_warning[], s2_input_prerequisite[];
extern const char s2_input_refusal[], s2_live_unavailable[];

int s2_le_version(const S2Reader *, S2Version *);
/* When supplied, live_input receives the DOS compatibility result. */
int s2_dos_pair_accepted(unsigned version, SU32 caps, int *live_input);
int s2_input_capable(const S2Version *);
int s2_input(const S2Inventory *, const SPlan *, SFacts *);

int s2_dos_plan(const S2Inventory *, const SCommand *, SPlan *);
typedef struct {
    SState state;
    SSpan owner;
    SJWord cluster;
    int alias_conflict, chain_verified;
} S2BootEndpoint;

SJState s2_boot_endpoints(const SEffect *, const S2BootEndpoint *, const S2BootEndpoint *,
                          const S2BootEndpoint *saved);
int s2_config_choice(SSpan, SSpan, SSpan);
int s2_batch_trace(SSpan, SSpan, SSpan, int, int, int (*)(void *, SSpan), void *);
int s2_stage_pair(SSpan, SSpan);
int s2_startup_file(SSpan, int, SSpan *);
int s2_boot_move(const SEffect *);
int s2_same_boot_programs(const SBootProgram *, unsigned, const SBootProgram *, unsigned);
int s2_boot_inputs_match(const S2BootFiles *, const SFlatBoot *);
int s2_boot_cut(const S2BootFiles *, const S2BootProof *, S2BootCut, SJDirection);
int s2_publish(const S2BootFiles *, const S2BootProof *, SPlan *);
int s2_dos_proof(const S2BootTrial *, const S2Evidence *, SEvidence *);
S2EnhancedStatus s2_enhanced(const S2Enhanced *);
SSpan s2_fd_prefix(SSpan);
int s2_fd_trial_name(SSpan, const SSpan *, unsigned, SSpan *);
int s2_trial_name(SSpan, const SSpan *, unsigned, SSpan *);
extern const char s2_enhanced_restriction[];

int s2_device_options(SSpan, SSpan, const S2Policy *, S2Edit *);
int s2_device_valid(void *, SSpan);
int s2_ini_options_valid(SSpan);
/* Produce the option effects in a plan with an empty effect list. The caller
 * supplies the plan operation and retains the policy workspace through seal. */
int s2_9x_options(const S2Inventory *, const S2Policy *, SPlan *);
int s2_mover(const S2Inventory *, const SCommand *, S2Move *);

int s2_parse_raw(SSpan, int, S2Input *, SInput *, SSpan *);
unsigned s2_target_key(const S2Target *, void *, unsigned);
int s2_inventory(const S2IO *, const S2Target *, S2Inventory *);
int s2_plan(const SCommand *, const S2Inventory *, const S2Media *, const SRecipe *, SPlan *);
int s2_boot_recipe(const SPlan *, const SRecipe *, const S2Target *);
int s2_boot_parent(const SPlan *, const SPlan *);
int s2_tail_tag(SSpan, SSpan *, SU32 *, SU32 *);
int s2_hold_step(const SEffect *);
int s2_system_hive(const SObject *);
int s2_schema_shape(const SPlan *, const S2Target *);
int s2_guard(const SEffect *, const S2Inventory *, SJDirection);
int s2_authorize(const SEffect *, const S2Inventory *);
int s2_equal(SSpan, SSpan);
int s2_object_equal(const SObject *, const SObject *);
int s2_state_equal(const SState *, const SState *);

int s2_seal(const SPlan *, S2RecipeStore *, SRecipe *);
int s2_bind(const SCheckpoint *, S2RecipeStore *, SPlan *, SRecipe *);
int s2_attach(S2Context *, const S2IO *);
int s2_execute(S2Context *, SWorkspace *, SCheckpoint *, const SRecipe *,
               SRequest, SResult *);
int s2_dispatch(S2Context *, SWorkspace *, SCheckpoint *, SSpan, SEntry,
                const S2Media *, SRecipe *, SDispatch *, SResult *);
#endif
