/* Test-only Configuration Manager readings for an unbound HID over I2C devnode. */
#include "pnpint.h"

#ifdef PLAT_TEST_DEVNODE_PROBE
static const char probe_marker[] = "PLAT_TEST_DEVNODE_PROBE_MARKER";
static const char probe_device_id[] = "PLATI2C\\HID\\PROBE00";
static const char probe_hardware_id[] = "PLATI2C\\HID";
static const char probe_description[] = "HID over I2C Device (RDC)";

static u32 probe_dn, probe_sampled_at;
static int probe_preexisting;
static enum { PROBE_NEW, PROBE_WAIT_2S, PROBE_WAIT_10S, PROBE_DONE } probe_phase;

static int probe_read_status(u32 dn)
{
    char id[128] = { 0 };
    u32 status = 0, problem = 0, r;
    r = cm_get_device_id(dn, id, sizeof(id) - 1, 0);
    if (r != CR_SUCCESS || strncmp(id, probe_device_id, sizeof(probe_device_id))) {
        kprintf("probe: node gone dn=%08lx id_rc=%lx id=%s\n", dn, r, r == CR_SUCCESS ? id : "");
        return 0;
    }
    r = cm_get_devnode_status(&status, &problem, dn, 0);
    if (r == CR_INVALID_DEVNODE || r == CR_NO_SUCH_DEVNODE) {
        kprintf("probe: node gone dn=%08lx status_rc=%lx\n", dn, r);
        return 0;
    }
    kprintf("probe: dn=%08lx status_rc=%lx flags=%08lx problem=%lu\n", dn, r, status, problem);
    kprintf("probe: dn=%08lx id_rc=%lx id=%s\n", dn, (u32)CR_SUCCESS, id);
    return 1;
}

/* Called at Appy time after a PnP sync, once the platform core is running. */
void devnode_probe_tick(int *in_sync)
{
    u32 parent = 0, dn = 0, elapsed, r;
    if (probe_phase == PROBE_DONE) return;
    if (probe_phase == PROBE_NEW) {
        probe_phase = PROBE_DONE;     /* One attempt per loaded probe. */
        kprintf("%s\n", probe_marker);
        kprintf("probe: NTKERN lookup skipped (device id unavailable)\n");
        /* PLAT has no non-PCI child parent of its own. Use the CM root. */
        r = cm_locate_devnode(&parent, NULL, 0);
        if (r != CR_SUCCESS || !parent) {
            kprintf("probe: locate root rc=%lx dn=%08lx\n", r, parent);
            return;
        }
        /* CONFIGMG's VxD create service has no flag to hold installation until
           the caller writes the hardware key. Use normal creation and write
           the identity as soon as it returns a new node. */
        *in_sync = 1;          /* Creation can call back into PLAT's enumerator. */
        r = cm_create_devnode(&dn, probe_device_id, parent, CM_CREATE_DEVNODE_NORMAL);
        *in_sync = 0;
        probe_preexisting = r == CR_ALREADY_SUCH_DEVNODE;
        kprintf("probe: create rc=%lx dn=%08lx parent=%08lx%s\n",
                r, dn, parent, probe_preexisting ? " preexisting" : "");
        if (probe_preexisting) {
            if (!dn) {
                r = cm_locate_devnode(&dn, probe_device_id, 0);
                kprintf("probe: locate preexisting rc=%lx dn=%08lx\n", r, dn);
                if (r != CR_SUCCESS || !dn) return;
            }
        } else {
            if (r != CR_SUCCESS || !dn) return;
            r = cm_write_registry_value(dn, NULL, "HardwareID", REG_SZ, probe_hardware_id,
                                        sizeof(probe_hardware_id), CM_REGISTRY_HARDWARE);
            kprintf("probe: HardwareID write rc=%lx\n", r);
            if (r != CR_SUCCESS) {
                kprintf("probe: identity write failed (HardwareID)\n");
                return;
            }
            r = cm_write_registry_value(dn, NULL, "DeviceDesc", REG_SZ, probe_description,
                                        sizeof(probe_description), CM_REGISTRY_HARDWARE);
            kprintf("probe: DeviceDesc write rc=%lx\n", r);
            if (r != CR_SUCCESS) {
                kprintf("probe: identity write failed (DeviceDesc)\n");
                return;
            }
        }
        probe_dn = dn;
        kprintf("probe: initial reading%s\n", probe_preexisting ? " preexisting" : "");
        if (!probe_read_status(dn)) return;
        probe_sampled_at = plat_ms();
        probe_phase = PROBE_WAIT_2S;
        return;
    }
    elapsed = plat_ms() - probe_sampled_at;
    if (elapsed < (probe_phase == PROBE_WAIT_2S ? 2000UL : 10000UL)) return;
    kprintf("probe: follow-up after %lu ms%s\n", elapsed, probe_preexisting ? " preexisting" : "");
    if (!probe_read_status(probe_dn)) {
        probe_phase = PROBE_DONE;
        return;
    }
    probe_sampled_at = plat_ms();
    probe_phase = probe_phase == PROBE_WAIT_2S ? PROBE_WAIT_10S : PROBE_DONE;
}
#endif
