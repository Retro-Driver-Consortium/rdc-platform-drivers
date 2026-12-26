
#include "setupres.h"

int setup_result(const SResult *results, unsigned count)
{
    int seen[S_RESULT_OWNER + 1] = { 0 };
    int changed = 0;
    unsigned i;

    for (i = 0; i < count; ++i) {
        if (results[i].code >= S_RESULT_DONE &&
            results[i].code <= S_RESULT_OWNER)
            seen[results[i].code] = 1;
        changed |= results[i].changed != 0;
    }
    if (seen[S_RESULT_PARTIAL])
        return S_RESULT_PARTIAL;
    if (seen[S_RESULT_PENDING])
        return S_RESULT_PENDING;
    if (changed && seen[S_RESULT_RESTART])
        return S_RESULT_RESTART;
    if (seen[S_RESULT_OWNER])
        return S_RESULT_OWNER;
    if (seen[S_RESULT_REFUSED])
        return S_RESULT_REFUSED;
    return seen[S_RESULT_RESTART] ? S_RESULT_RESTART : S_RESULT_DONE;
}
