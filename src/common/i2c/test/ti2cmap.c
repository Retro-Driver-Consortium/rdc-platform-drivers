#include <stdio.h>
#include "i2c_result.h"

#define NONE I2C_ISSUE_NONE
#define ISSUED I2C_ISSUE_ISSUED
#define UNKNOWN I2C_ISSUE_UNKNOWN
#define LIVE I2C_REVOKE_NONE
#define BEFORE I2C_REVOKE_BEFORE_COMMAND
#define AFTER I2C_REVOKE_AFTER_ISSUE
#define LOST I2C_REVOKE_UNKNOWN_PROGRESS

static const I2C_TYPED_OUTCOME timeout = {PLAT_I2C_TIMEOUT, 0};
static const I2C_TYPED_OUTCOME pre_issue_timeout = {PLAT_I2C_TIMEOUT, 1};
static const I2C_TYPED_OUTCOME pending = {PLAT_I2C_PENDING, 0};
static const I2C_TYPED_OUTCOME idle = {PLAT_I2C_IDLE, 0};
static const I2C_TYPED_OUTCOME deferred = {PLAT_I2C_DEFERRED, 0};
static const I2C_TYPED_OUTCOME unsupported = {PLAT_I2C_UNSUPPORTED, 0};
static const I2C_TYPED_OUTCOME completed = {PLAT_I2C_OK, 0};
static const I2C_TYPED_OUTCOME pre_issue_completed = {PLAT_I2C_OK, 1};
static const I2C_TYPED_OUTCOME pre_issue_deferred = {PLAT_I2C_DEFERRED, 1};
static const I2C_TYPED_OUTCOME pre_issue_nack = {PLAT_I2C_NACK, 1};
static const I2C_TYPED_OUTCOME pre_issue_err = {PLAT_I2C_ERR, 1};
static const I2C_TYPED_OUTCOME pre_issue_not_ready = {PLAT_I2C_NOT_READY, 1};
static const I2C_TYPED_OUTCOME pre_issue_no_target = {PLAT_I2C_NO_TARGET, 1};
static const I2C_TYPED_OUTCOME pre_issue_denied = {PLAT_I2C_DENIED, 1};
static const I2C_TYPED_OUTCOME pre_issue_wake_failed = {PLAT_I2C_WAKE_FAILED, 1};
static const I2C_TYPED_OUTCOME pre_issue_unsupported = {PLAT_I2C_UNSUPPORTED, 1};
static const I2C_TYPED_OUTCOME invalid = {-1, 1};
static const I2C_TYPED_OUTCOME below_unsupported = {PLAT_I2C_UNSUPPORTED - 1, 1};
static const I2C_TYPED_OUTCOME above_nack = {PLAT_I2C_NACK + 1, 1};
static const I2C_TYPED_OUTCOME above_deferred = {PLAT_I2C_DEFERRED + 1, 0};

static const struct {
    const char *Name;
    int Native;
    I2C_ISSUE_STATE Issue;
    I2C_REVOCATION Revoked;
    const I2C_TYPED_OUTCOME *Typed;
    int Logical;
    plat_u8 NoBytes;
} cases[] = {
    {"busy before issue", -3, NONE, LIVE, 0, PLAT_I2C_NOT_READY, 1},
    {"not ready before issue", -2, NONE, LIVE, 0, PLAT_I2C_NOT_READY, 1},
    {"reject busy after issue", -3, ISSUED, LIVE, 0, PLAT_I2C_ERR, 0},
    {"reject busy with unknown progress", -3, UNKNOWN, LIVE, 0, PLAT_I2C_ERR, 0},
    {"reject not ready after issue", -2, ISSUED, LIVE, 0, PLAT_I2C_ERR, 0},
    {"reject not ready with unknown progress", -2, UNKNOWN, LIVE, 0, PLAT_I2C_ERR, 0},
    {"typed result cannot mask invalid admission", -2, ISSUED, LIVE, &completed, PLAT_I2C_ERR, 0},

    {"revoke admitted request before command", -1, NONE, BEFORE, 0, PLAT_I2C_NOT_READY, 1},
    {"revoke after command", 0, ISSUED, AFTER, 0, PLAT_I2C_NOT_READY, 0},
    {"revoke with unknown progress", -1, UNKNOWN, LOST, 0, PLAT_I2C_NOT_READY, 0},
    {"revocation overrides typed success", 0, NONE, BEFORE, &completed, PLAT_I2C_NOT_READY, 1},
    {"revocation overrides typed failure", -1, ISSUED, AFTER, &pre_issue_timeout, PLAT_I2C_NOT_READY, 0},
    {"revocation overrides native admission", -3, UNKNOWN, LOST, 0, PLAT_I2C_NOT_READY, 0},
    {"unknown revocation progress suppresses proof", -2, NONE, LOST, 0, PLAT_I2C_NOT_READY, 0},
    {"before-command revocation with conflicting issue", -1, ISSUED, BEFORE, 0, PLAT_I2C_NOT_READY, 0},
    {"before-command revocation without issue proof", -1, UNKNOWN, BEFORE, 0, PLAT_I2C_NOT_READY, 0},

    {"loss at completion overrides short success", 0, ISSUED, AFTER, &completed, PLAT_I2C_NOT_READY, 0},
    {"loss at completion overrides pre-command busy", -3, NONE, BEFORE, 0, PLAT_I2C_NOT_READY, 1},
    {"loss at completion with unknown progress", 0, UNKNOWN, LOST, &completed, PLAT_I2C_NOT_READY, 0},

    {"ordinary failure before command", -1, NONE, LIVE, 0, PLAT_I2C_ERR, 0},
    {"ordinary failure after command", -1, ISSUED, LIVE, 0, PLAT_I2C_ERR, 0},
    {"ordinary failure with unknown progress", -1, UNKNOWN, LIVE, 0, PLAT_I2C_ERR, 0},
    {"positive native without typed result", 1, ISSUED, LIVE, 0, PLAT_I2C_ERR, 0},
    {"native success", 0, ISSUED, LIVE, 0, PLAT_I2C_OK, 0},
    /* The provider passes the same status for a full or short successful read. */
    {"native success with unknown progress", 0, UNKNOWN, LIVE, 0, PLAT_I2C_OK, 0},

    {"typed completion", -1, ISSUED, LIVE, &completed, PLAT_I2C_OK, 0},
    {"typed pending before issue", 0, NONE, LIVE, &pending, PLAT_I2C_PENDING, 0},
    {"typed idle", 0, NONE, LIVE, &idle, PLAT_I2C_IDLE, 0},
    {"typed defer before issue", -1, NONE, LIVE, &deferred, PLAT_I2C_DEFERRED, 0},
    {"typed completion with pre-issue flag", -1, NONE, LIVE, &pre_issue_completed, PLAT_I2C_OK, 0},
    {"typed defer with pre-issue flag", -1, NONE, LIVE, &pre_issue_deferred, PLAT_I2C_DEFERRED, 0},
    {"typed NACK before issue", -1, NONE, LIVE, &pre_issue_nack, PLAT_I2C_NACK, 1},
    {"typed ERR before issue", -1, NONE, LIVE, &pre_issue_err, PLAT_I2C_ERR, 1},
    {"typed NOT_READY before issue", -1, NONE, LIVE, &pre_issue_not_ready, PLAT_I2C_NOT_READY, 1},
    {"typed NO_TARGET before issue", -1, NONE, LIVE, &pre_issue_no_target, PLAT_I2C_NO_TARGET, 1},
    {"typed DENIED before issue", -1, NONE, LIVE, &pre_issue_denied, PLAT_I2C_DENIED, 1},
    {"typed WAKE_FAILED before issue", -1, NONE, LIVE, &pre_issue_wake_failed, PLAT_I2C_WAKE_FAILED, 1},
    {"typed UNSUPPORTED before issue", -1, NONE, LIVE, &pre_issue_unsupported, PLAT_I2C_UNSUPPORTED, 1},
    {"typed failure without guarantee", -1, NONE, LIVE, &unsupported, PLAT_I2C_UNSUPPORTED, 0},
    {"typed timeout after issue", -1, ISSUED, LIVE, &timeout, PLAT_I2C_TIMEOUT, 0},
    {"typed failure with guarantee", -1, NONE, LIVE, &pre_issue_timeout, PLAT_I2C_TIMEOUT, 1},
    {"typed guarantee conflicts with issue", -1, ISSUED, LIVE, &pre_issue_timeout, PLAT_I2C_TIMEOUT, 0},
    {"typed guarantee lacks issue proof", -1, UNKNOWN, LIVE, &pre_issue_timeout, PLAT_I2C_TIMEOUT, 0},
    {"typed result below UNSUPPORTED", 0, NONE, LIVE, &below_unsupported, PLAT_I2C_ERR, 0},
    {"typed result above NACK", 0, NONE, LIVE, &above_nack, PLAT_I2C_ERR, 0},
    {"typed result above DEFERRED", 0, NONE, LIVE, &above_deferred, PLAT_I2C_ERR, 0},
    {"unknown typed result", 0, NONE, LIVE, &invalid, PLAT_I2C_ERR, 0},
    {"unknown native result", -42, NONE, LIVE, 0, PLAT_I2C_ERR, 0}
};

int main(void)
{
    unsigned int i;
    int failed = 0;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        plat_u8 no_bytes = 0xff;
        int result = I2cMapResult(cases[i].Native, cases[i].Issue, cases[i].Revoked,
                                  cases[i].Typed, &no_bytes);
        if (result != cases[i].Logical || no_bytes != cases[i].NoBytes) {
            printf("FAIL %s: got %d/%u, expected %d/%u\n", cases[i].Name,
                   result, (unsigned int)no_bytes, cases[i].Logical,
                   (unsigned int)cases[i].NoBytes);
            failed = 1;
        }
    }
    if (!failed)
        printf("I2C result mapping: %u cases passed\n", i);
    return failed;
}
