/* Shared DesignWare matches for the firmware scan and PnP role table. */
#include "lpssids.h"
/* DW_ACPI(id, kind, MHz): kind 0 has no private registers, 1 (Bay Trail) and
   2 (Haswell) have them at 0x800, 3 (Sunrise Point, Broxton and Apollo Lake)
   at 0x200 as the PCI functions of those chipsets do. Ids and clocks of kind 3
   follow Linux intel-lpss-acpi (GPL-2.0), except 80865AAE to 80865AB6: that
   driver gives every Apollo Lake controller the id 80865AAC. The numbers are
   the PCI ids of the other Apollo Lake controllers. */
DW_OLD(0F41)
DW_OLD(0F42)
DW_OLD(0F43)
DW_OLD(0F44)
DW_OLD(0F45)
DW_OLD(0F46)
DW_OLD(0F47)
DW_OLD(22C1)
DW_OLD(22C2)
DW_OLD(22C3)
DW_OLD(22C4)
DW_OLD(22C5)
DW_OLD(22C6)
DW_OLD(22C7)
DW_OLD(9C61)
DW_OLD(9C62)
DW_OLD(9CE1)
DW_OLD(9CE2)
DW_ACPI(INT33C2, 2, 100)
DW_ACPI(INT33C3, 2, 100)
DW_ACPI(INT3432, 2, 100)
DW_ACPI(INT3433, 2, 100)
DW_ACPI(80860F41, 1, 133)
DW_ACPI(808622C1, 1, 133)
DW_ACPI(INT3446, 3, 120)
DW_ACPI(INT3447, 3, 120)
DW_ACPI(80865AAC, 3, 133)
DW_ACPI(80865AAE, 3, 133)
DW_ACPI(80865AB0, 3, 133)
DW_ACPI(80865AB2, 3, 133)
DW_ACPI(80865AB4, 3, 133)
DW_ACPI(80865AB6, 3, 133)
DW_ACPI(AMD0010, 0, 133)
DW_ACPI(AMDI0010, 0, 150)
DW_ACPI(AMDI0510, 0, 150)
DW_ACPI(HYGO0010, 0, 150)
DW_ACPI(INTC10EF, 0, 100)
/* THC_PCI(id): Intel Touch Host Controller in HIDI2C mode, matched by id alone.
   Only the amd64 WDM image defines it. Ids from Linux intel-thc-hid (GPL-2.0). */
#ifdef THC_PCI
THC_PCI(A848)
THC_PCI(A84A)
THC_PCI(E348)
THC_PCI(E34A)
THC_PCI(E448)
THC_PCI(E44A)
THC_PCI(4D48)
THC_PCI(4D4A)
THC_PCI(D348)
THC_PCI(D34A)
#endif
