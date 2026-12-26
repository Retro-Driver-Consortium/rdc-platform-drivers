#ifndef SETUPRES_H
#define SETUPRES_H

typedef enum {
    S_RESULT_DONE = 0,
    S_RESULT_REFUSED = 1,
    S_RESULT_PARTIAL = 2,
    S_RESULT_RESTART = 3,
    S_RESULT_PENDING = 4,
    S_RESULT_OWNER = 5
} SResultCode;

typedef struct {
    SResultCode code;
    int changed;
} SResult;

int setup_result(const SResult *, unsigned count);

#endif
