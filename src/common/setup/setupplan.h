#ifndef SETUPPLAN_H
#define SETUPPLAN_H

#include <limits.h>
#include "setupcmd.h"
#include "journal.h"

#if CHAR_BIT != 8
#error setup requires eight-bit bytes
#endif
#if UINT_MAX == 0xffffffffUL
typedef unsigned int SU32;
#elif ULONG_MAX == 0xffffffffUL
typedef unsigned long SU32;
#else
#error setup requires a 32-bit unsigned type
#endif

#define SP_VERSION 4u

typedef enum { SP_FORWARD, SP_INVERSE } SDirection;
typedef enum {
    SP_NT3, SP_NT4, SP_2000, SP_XP, SP_XP64, SP_SERVER_2003
} SOSRow;
typedef enum { SP_X86, SP_X64 } SArch;
typedef enum { SP_IGNORE, SP_WARN, SP_BLOCK } SPrompt;
typedef enum {
    SP_IMAGE, SP_SERVICE, SP_PARAMETER, SP_PACKAGE, SP_BINDING,
    SP_PRIVATE_SETTING, SP_REGISTRATION,
    SP_DOS_STARTUP, SP_FLAT_INI, SP_FLAT_FILE, SP_FAT_RENAME,
    SP_9X_HIVE, SP_9X_VALUE, SP_9X_HOLD, SP_9X_BIND, SP_FLAT_ATTRS,
    SP_BOOT_PREREQUISITE
} SKind;
typedef enum { SP_INSTANCE, SP_CONTROL_SET, SP_SHARED } SScope;
typedef enum { SP_ABSENT, SP_PRESENT } SPresence;
typedef enum { SP_DWORD, SP_STRING, SP_BINARY } SValueType;

typedef struct {
    SOSRow row;
    SArch arch;
    SSpan installation, volume, registry_view;
    SSpan control_set, select_snapshot;
} STarget;

typedef struct {
    SKind kind;
    SScope scope;
    SSpan object;
    SSpan field;
} SObject;

typedef struct {
    SPresence presence;
    union {
        struct { SSpan content; SArch arch; } image;
        struct {
            SU32 type, start, error_control;
            SSpan image_path, group;
        } service;
        /* Flat effects use this arm for typed values and exact state bytes. */
        struct { SValueType type; SU32 dword; SSpan data; } value;
        struct {
            SSpan ids, section, sys, inf, catalog, published_inf;
            SSpan native_artifacts;
            SArch arch;
        } package;
        struct { SSpan ids, package, resources; } binding;
        struct { SSpan worker, removal_command, add_remove; } registration;
    } data;
} SState;

typedef struct {
    SObject object;
    SState before, after;
} SChange;

typedef struct {
    SSpan rule;
    SOperation operation;
    SChange forward, inverse;
    SSpan owner_before, owner_after, first_original, pre_run;
    const SSpan *dependencies;
    unsigned dependency_count;
    SSpan reference_scope;
    const SChange *children, *inverse_children;
    unsigned child_count, inverse_child_count;
    SSpan queue, intended_boot, intended_set, effective_readback;
    SU32 required_clear;  /* Kernel-required attribute bits for a startup rename. */
} SEffect;

/* Resolved flat DOS publication, in startup-file order. */
#define SP_BOOT_LINES 2u
typedef struct {
    SSpan choice, block, path, image, tail;
} SBootLine;

typedef struct {
    unsigned count;
    SBootLine line[SP_BOOT_LINES];
} SBootLines;

typedef struct {
    SSpan image, manifest, core, modules, invariant;
    unsigned version, size, optline, invariant_offset, route;
    SU32 flags, caps;
} SBootResident;

#define SP_BOOT_PROGRAMS 16u
typedef struct {
    SSpan invocation, executable, hash;
    SU32 size, attributes;
} SBootProgram;

typedef struct {
    SSpan startup;
    SU32 installation, generation;
    SBootLines before, after;
    /* Choices remain explicit even when a profile has no resident. */
    SSpan old_choice, trial_choice;
    unsigned published, freedos;
    SState config_before, config_after, original_startup, guarded_startup;
    SSpan batch_name, original_name, includes_before, includes_after;
    SU32 attempt, after_boot;
    unsigned absent_route, resident_count;
    SBootResident resident[2u * SP_BOOT_LINES];
    unsigned default_startup_known, program_count;
    SState default_startup;
    SBootProgram programs[SP_BOOT_PROGRAMS];
    /* Ordered versioned route-control records, in sealed wire encoding. */
    SSpan route_identity;
} SFlatBoot;

typedef struct {
    unsigned version;
    STarget target;
    SOperation operation;
    SSpan manifest, source, inventory;
    SSpan rights, space, filesystem, boot;
    int unattended;
    const SEffect *effects;
    unsigned effect_count;
    /* Separate sealed retirement primitives for the flat journal. */
    const SEffect *cleanup;
    unsigned cleanup_count;
    SFlatBoot flat_boot;
    /* Optional S2 continuation bindings. */
    SSpan pair_image, pair_inf;
    unsigned live_requirements;
    SU32 resident_options, resident_options2;
} SPlan;

typedef enum {
    SP_I2C_NONE, SP_I2C_FLAT_SUFFIX, SP_I2C_NT_LEGACY, SP_I2C_NT_WDM,
    SP_I2C_NATIVE
} SI2cBinding;

typedef enum {
    SP_PROVIDER_NONE, SP_PROVIDER_VXD, SP_PROVIDER_386, SP_PROVIDER_DOS,
    SP_PROVIDER_NT_LEGACY, SP_PROVIDER_NT_WDM
} SProviderKind;

typedef enum {
    SP_TRANSPORT_ABSENT, SP_TRANSPORT_LEGACY_IOCTL, SP_TRANSPORT_WDM_QUERY
} SI2cTransport;

typedef struct {
    SProviderKind kind;
    /* Inventory rows carry verified membership, content and ownership. */
    SSpan manifest, image_hash, owner;
    SSpan core_manifest, core_hash;  /* DOS only */
    SPresence version_present, capabilities_present;
    SU32 version_ms, version_ls;    /* Fixed file-version words */
    SU32 capabilities;             /* Live report in inventory */
} SProvider;

typedef struct {
    SSpan identity, source;
    SOSRow row;
    SArch arch;
    const SEffect *rules;
    unsigned rule_count;
    SI2cBinding i2c_binding;
    SProvider flat_provider, nt_i2c_provider;
    int require_live_flat;
} SManifest;

typedef struct {
    SObject object;
    SState current;
    SSpan owner, first_original, pre_run, reference_scope;
    unsigned other_references;
} SObserved;

typedef enum { SP_DEVICE_OTHER, SP_PLATFORM_CONTROLLER, SP_INPUT_DEVICE } SDeviceClass;

typedef struct {
    SSpan instance;
    SDeviceClass device_class;
} SDeviceInstance;

typedef struct {
    STarget target;
    SSpan identity, worker, rights, space, filesystem, boot;
    const SObserved *objects;
    unsigned object_count;
    /* Independently admitted device identities for this target. */
    const SDeviceInstance *devices;
    unsigned device_count;
    const SSpan *references;
    unsigned reference_count;
    int row_admitted, catalog_trusted;
    SPrompt prompt;
    int owner_conflict, stand_down_complete;
    int alternate_paths_safe, coordinated_transition;
    int input_boot_proved, sole_input_route;
    SSpan consumed_queue, effective_readback;
    SSpan effective_boot, effective_set;
    SProvider flat_provider;
    /* Verified offline candidate image and manifest for admission and writes. */
    SProvider nt_i2c_candidate;
    /* Loaded provider identity and observed transport for post-load Verify. */
    SProvider nt_i2c_live;
    SI2cTransport nt_i2c_transport;
} SInventory;

typedef enum {
    SP_OK, SP_SCHEMA, SP_PREREQUISITE, SP_OWNER, SP_UNIMPLEMENTED
} SPlanStatus;

typedef enum {
    SP_GUARD_OK, SP_GUARD_BLOCKED, SP_GUARD_UNIMPLEMENTED
} SGuardStatus;

int sp_validate(const SPlan *, const SManifest *, const SInventory *);
/* Under the writer lock, validate before starting or staging a new recipe. */
int sp_start(const SPlan *, const SManifest *, const SInventory *,
             const SIO *, SWorkspace *, SCheckpoint *, const SRecipe *);
int sp_guard(const SEffect *, const SManifest *, const SInventory *,
             SDirection);
/* Check intended live state and consumed queue after deferred work. */
int sp_verify(const SEffect *, const SManifest *, const SInventory *);
/* Guard one registration child immediately before its write or inverse. */
int sp_guard_child(const SEffect *, const SManifest *, const SInventory *,
                   SDirection, unsigned index);

#endif
