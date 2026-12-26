#ifndef S2_FIXTURE_H
#define S2_FIXTURE_H

#if defined(__DOS__)
void s2_fixture_complete(const char *name);
#define S2_COMPLETE(name) s2_fixture_complete(name)
#else
#define S2_COMPLETE(name) ((void)0)
#endif

#endif
