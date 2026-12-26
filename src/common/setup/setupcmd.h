#ifndef SETUPCMD_H
#define SETUPCMD_H

typedef struct {
    const char *bytes;
    unsigned length;
} SSpan;

typedef enum {
    S_ENTRY_DOS_SETUP, S_ENTRY_DOS_INST, S_ENTRY_DOS_UNIN,
    S_ENTRY_9X_WIN, S_ENTRY_9X_BOX, S_ENTRY_NT
} SEntry;

typedef enum { S_INSTALL, S_UPGRADE, S_UNINSTALL } SOperation;
typedef enum { S_NEW, S_RESUME, S_VERIFY, S_RECOVER } SContinuation;
typedef enum { S_MODE_NONE, S_MODE_DOS, S_MODE_REAL, S_MODE_ENH } SMode;
typedef enum { S_OMITTED, S_SELECTED, S_DESELECTED } SChoice;

#define S_FLAG_LIST       0x01u
#define S_FLAG_YES        0x02u
#define S_FLAG_UNATTENDED 0x04u
#define S_FLAG_NOPAUSE    0x08u
#define S_FLAG_HELP       0x10u
#define S_FLAG_KEEP       0x20u

typedef struct {
    const SSpan *tokens;
    unsigned count;
    /* Tokens end at /O. The adapter supplies its original operand bytes. */
    SSpan device_tail;
} SInput;

typedef struct {
    SEntry entry;
    SOperation operation;
    int explicit_operation;
    SContinuation continuation;
    SMode mode;
    unsigned flags;
    SChoice i2c, smbus, pcireloc, dos;
    char boot_drive;
    SSpan windows, log, device_tail;
} SCommand;

typedef enum {
    S_PARSE_OK, S_PARSE_SYNTAX, S_PARSE_UNIMPLEMENTED
} SParseStatus;

typedef enum {
    S_INPUT_UNCONFIRMED, S_INPUT_CONFIRMED, S_INPUT_DECLINED
} SConfirmation;

typedef struct {
    /* Observations supplied by an adapter. Selection itself performs no I/O. */
    int target_matches;
    int eligible_dos_profile;
    char recorded_drive;
    SContinuation pending_action;
    SSpan next_command;
    int competing_owner, incomplete_stand_down;
    int plan_admitted, keep_admitted;
    int outage, keyboard_survives, pointer_survives;
    SConfirmation confirmation;
    /* Validate verbatim tail with inherited options and loader chunk rules. */
    int (*device_valid)(void *, SSpan);
    void *device_context;
} SFacts;

typedef enum {
    S_ACTION_USAGE, S_ACTION_TARGET_PROMPT, S_ACTION_INVENTORY,
    S_ACTION_LOCK, S_ACTION_OWNER_CHECK, S_ACTION_PLAN_CHECK,
    S_ACTION_OUTAGE_WARNING, S_ACTION_CONFIRM_INPUT,
    S_ACTION_OPEN_LOG, S_ACTION_START_WORKER
} SAction;

#define S_MAX_ACTIONS 10

typedef struct {
    /* Ordered decisions. The adapter must obtain fresh evidence before writes.
       On S_ACTION_TARGET_PROMPT, ask for the boot drive and call setup_select
       again with the chosen drive and matching target facts. Result 0 in
       that prompt dispatch is not an exit code. */
    SAction actions[S_MAX_ACTIONS];
    unsigned count;
    int result;
    char boot_drive;
    SContinuation pending_action;
    SSpan next_command;
    /* When set, the Setup UI must display this refusal once. */
    SSpan input_refusal;
} SDispatch;

typedef enum {
    S_SELECT_OK, S_SELECT_REFUSED, S_SELECT_UNIMPLEMENTED
} SSelectStatus;

int setup_parse(const SInput *, SEntry, SCommand *);
int setup_select(const SCommand *, const SFacts *, SDispatch *);

#endif
