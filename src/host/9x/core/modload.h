/* modload.h - DOS core module lifecycle, called with the core serialized. */
#ifndef MODLOAD_H
#define MODLOAD_H

void mod_window(u32 base);
int mod_load(const void *image, u32 size);
void mod_poll(void);
void mod_shutdown(void);
void mod_resume(void);

#endif
