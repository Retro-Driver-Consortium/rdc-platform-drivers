/*
 * Link-only fixture for the legacy image import check.
 */
#include "ntdrv.h"

static void NTAPI PlantMutex(void)
{
    static KMUTEX Mutex;

    KeInitializeMutex(&Mutex, 0);
}

/* An initialized data reference keeps the fixture in the linked image. */
void (NTAPI *PlantMutexReference)(void) = PlantMutex;
