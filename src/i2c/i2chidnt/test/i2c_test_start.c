/* Assigned controller resources, firmware ownership and access revocation. */
#define PLAT_I2C_WDM
#ifndef MAXULONG
#define MAXULONG 0xFFFFFFFFUL
#endif
#include "i2c_test_hw.inc"

int main(void)
{
    int controller, count, candidates, before, sleeps;
    BOOLEAN fallback;
    I2C_TARGET *target;
    I2C_TARGET_INFO info;
    UCHAR address, data;

    g_cmd = 2;
    g_ini_available = 1;
    g_bar = 0x90000004UL;
    chk(I2cControllerAssign(0x90000000, (UCHAR *)g_dw, 0x80, MAXULONG, 0, 1, 133) < 0 &&
        g_mmio == 0, "short START range cannot touch DesignWare or LPSS registers");
    chk(I2cControllerAssign(0x90000000, (UCHAR *)g_dw, 0x804, MAXULONG, 0, 1, 133) < 0 &&
        g_mmio == 0 && g_dw[0x804 / 4] == 0, "LPSS reset register must fit in its START range");
    g_bad_type = 1;
    chk(I2cControllerAssign(0x90000000, (UCHAR *)g_dw, sizeof(g_dw),
                            MAXULONG, 0, 0, 133) < 0 && NCtrl == 0,
        "wrong component signature leaves an unknown function alone");
    g_bad_type = 0;
    chk(I2cControllerAssign(0x90000000, (UCHAR *)g_dw, 0x204, MAXULONG, 0, 3, 120) < 0 &&
        g_dw[0x204 / 4] == 0, "private registers at 0x200 must fit in their START range");
    controller = I2cControllerAssign(0x90000000, (UCHAR *)g_dw, 0x1000, MAXULONG, 0, 3, 120);
    chk(controller == 0 && g_dw[0x204 / 4] == 7 && g_dw[0x804 / 4] == 0 && g_pci_writes == 0 &&
        Ctrls[0]->Priv == 0x200 && Ctrls[0]->Rst == 7 && Ctrls[0]->ClkMhz == 120,
        "an ACPI controller of kind 3 leaves its reset at 0x204 and nowhere else");
    NCtrl = 0;
    memset(&Assigned[0], 0, sizeof(Assigned[0]));
    controller = I2cControllerAssign(0x90000000, (UCHAR *)g_dw, sizeof(g_dw), MAXULONG, 0, 1, 133);
    chk(controller == 0 && g_dw[0x804 / 4] == 3 && g_pci_writes == 0,
        "assigned DesignWare page starts without PCI configuration writes");
    if (controller < 0) return 1;
    before = g_mmio;
    chk(I2cControllerAssign(0x90000000, (UCHAR *)g_dw, sizeof(g_dw), MAXULONG, 0, 1, 133) < 0 &&
        g_mmio == before, "overlapping START ranges are rejected before controller I/O");
    I2cControllerSetAcpiPresent(TRUE);
    strcpy(Ctrls[0]->ControllerPath, "I2C0");
    NCand = 4;
    Cands[0].Addr = 0x2C;
    Cands[0].FromAml = Cands[0].FromAcpi = 1;
    Cands[0].Regs[0] = 1;
    Cands[0].NRegs = 1;
    strcpy(Cands[0].CtrlPath, "I2C0");
    strcpy(Cands[0].Path, "TPD0");
    Cands[1] = Cands[0];
    Cands[2] = Cands[0];
    strcpy(Cands[2].CtrlPath, "I2C1");
    Cands[3] = Cands[0];
    Cands[3].Addr = 0x2D;
    I2cControllerInit();
    chk(I2cControllerBus.Inventory(&count, &candidates, &fallback) == I2C_OK &&
        count == 1 && candidates == 4 && !fallback, "WDM inventory prohibits blind address scans");
    chk(I2cControllerChild(0, 0, &address) && address == 0x2C &&
        !I2cControllerChild(0, 1, &address) && !I2cControllerChild(0, 2, &address) &&
        I2cControllerChild(0, 3, &address) && address == 0x2D,
        "only unique and routed firmware targets become PDOs");
    {
        UCHAR family = 0;

        NProto = 1;
        Protos[0] = Cands[0];
        ProtoFamily[0] = I2C_FAMILY_ELAN;
        chk(!I2cControllerProtocolChild(0, 0, &address, &family),
            "an address of a HID candidate gets no protocol child");
        Protos[0].Addr = 0x30;
        chk(I2cControllerProtocolChild(0, 0, &address, &family) && address == 0x30 &&
            family == I2C_FAMILY_ELAN && !I2cControllerProtocolChild(0, 1, &address, &family),
            "a protocol node of its own address becomes a PDO");
        NProto = 0;
    }
    NCand = 3;
    chk(I2cControllerBus.Open(0, I2C_FALLBACK, 0x2C, &target, &info) == I2C_NO_TARGET,
        "the WDM bus refuses fallback even when requested by a client");
    I2cControllerDeviceOff(0, TRUE);
    before = g_mmio;
    chk(I2cControllerBus.Open(0, 0, 0, &target, &info) == I2C_NOT_READY &&
        g_mmio == before && ClientCount == 0, "HID late connect is deferred before touching sleeping hardware");
    I2cControllerDeviceOn(0);
    Cands[0].HasInt = Cands[0].HasRst = TRUE;
    g_gpio_refused = TRUE;
    chk(I2cHidStart(&I2cControllerBus) == I2C_OK && ClientCount == 1 &&
        g_hid_desc_reads == 1 && !g_second_desc_reads,
        "HID startup probes one routed target");
    if (ClientCount != 1) return 1;
    before = g_mmio;
    I2cHidService();
    chk(!Clients[0]->Target->IntReady && !Clients[0]->Target->RstReady &&
        g_mmio > before && !g_gpio_calls,
        "refused GPIO still lets the HID poll for input without driving reset");
    chk(I2cControllerBus.Evaluate(Clients[0]->Target, I2C_INI, NULL) == I2C_NO_TARGET &&
        g_ini_calls == 0 && g_ctrl_power_calls == 0,
        "WDM leaves controller power and _INI to the system");
    sleeps = g_sleep_commands;
    I2cHidClientSuspend();
    chk(g_device_power_offs == 1 && g_sleep_commands == sleeps + 1 &&
        g_sleep_at_ps3 == g_sleep_commands && ActiveClients == 0 && BusReferences == 1,
        "HID sends SET_POWER sleep before _PS3 and retains its bus reference");
    before = g_mmio;
    I2cHidService();
    chk(g_mmio == before, "suspended HID service never accesses the bus");
    I2cControllerDeviceOff(0, TRUE);
    chk(g_ctrl_power_offs == 0 && Ctrls[0]->Regs == (UCHAR *)g_dw,
        "controller D3 leaves AML to the system and retains the assigned mapping");
    I2cHidClientResume();
    chk(Clients[0]->ResumePending && ActiveClients == 0, "HID wake retries until its controller is ready");
    I2cControllerDeviceOn(0);
    I2cHidService();
    chk(!Clients[0]->ResumePending && ActiveClients == 1 && g_ctrl_power_calls == 0,
        "ready controller lets the worker restore HID input without controller AML");
    sleeps = g_sleep_commands;
    Cands[0].FromAml = FALSE;
    I2cHidClientSuspend();
    chk(g_sleep_commands == sleeps + 1 && g_device_power_offs == 1,
        "raw ACPI HID sends SET_POWER sleep without private _PS3");
    Cands[0].FromAml = TRUE;
    I2cControllerSetAcpiPresent(FALSE);
    before = g_ctrl_power_calls;
    chk(I2cControllerBus.Open(0, 0, 0x2C, &target, &info) == I2C_OK &&
        g_ctrl_power_calls == before + 1 && !g_ini_calls,
        "WDM without acpi.sys runs companion _PS0 at target open");
    if (target != NULL) I2cControllerBus.Close(target);
    before = g_ctrl_power_calls;
    I2cControllerDeviceOff(0, TRUE);
    chk(g_ctrl_power_offs == 1, "WDM without acpi.sys runs companion _PS3 on D3");
    g_ctrl_off = TRUE;
    g_power_step = 0;
    I2cControllerDeviceOn(0);
    chk(g_ctrl_power_calls == before + 1 && !g_ctrl_off && Ctrls[0]->Ready &&
        !g_unpowered_mmio, "WDM without acpi.sys runs companion _PS0 before D0 MMIO");

    I2cControllerDeviceOff(0, FALSE);
    before = g_mmio;
    I2cControllerDeviceOn(0);
    chk(Ctrls[0]->Regs == NULL && !Ctrls[0]->Ready && g_mmio == before,
        "stop clears the mapped pointer so a late D0 cannot re-enable transfers");
    chk(I2cControllerBus.Read(Clients[0]->Target, FALSE, &data, 1) == I2C_NOT_READY &&
        g_mmio == before, "surprise removal revokes access for existing targets");
    I2cHidStop();
    chk(BusReferences == 0 && ClientCount == 0 && g_mmio == before, "HID removal releases the target without hardware access");
    I2cControllerShutdown();
    printf("ti2cstart: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
