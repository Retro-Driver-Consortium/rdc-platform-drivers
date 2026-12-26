/* Legacy provider power and ownership against the simulated DesignWare bus. */
#include "i2c_test_hw.inc"

static int CountCtrls(void)
{
    UCHAR kind; char n[64], d[128]; int i, c = 0;
    for (i = 0; I2cHidInfo(i, &kind, n, sizeof(n), d, sizeof(d)); i++)
        if (kind == 1) c++;
    return c;
}

static int CountHids(void)
{
    UCHAR kind; char n[64], d[128]; int i, c = 0;
    for (i = 0; I2cHidInfo(i, &kind, n, sizeof(n), d, sizeof(d)); i++)
        if (kind == 2) c++;
    return c;
}


/* One read of the device while its line says there is nothing. */
static void ReadBesideLine(I2C_TARGET *target, const UCHAR *data, ULONG len)
{
    BOOLEAN value;
    g_now += LINE_CHECK_MS;
    if (I2cControllerBus.Gpio(target, I2C_GPIO_INTERRUPT, &value) == I2C_NO_TARGET) CheckLine(target, data, len);
}

/* A line that never answers is given up, a line that works is not. */
static void TestLine(void)
{
    static const UCHAR report[8] = { 8, 0, 1, 0, 0, 0, 0, 0 }, empty[8] = { 0 };
    DW_CTRL ctrl;
    I2C_TARGET target;
    I2C_CAND candidate;
    BOOLEAN value = TRUE;
    int i, n;

    memset(&ctrl, 0, sizeof(ctrl));
    memset(&target, 0, sizeof(target));
    memset(&candidate, 0, sizeof(candidate));
    candidate.HasInt = candidate.IntActiveLow = 1;
    target.Ctrl = &ctrl;
    target.Candidate = &candidate;
    target.IntReady = TRUE;
    target.LineChecked = g_now;
    BusRunning = BusAwake = ctrl.Ready = TRUE;
    g_line_level = 1;
    chk(I2cControllerBus.Gpio(&target, I2C_GPIO_INTERRUPT, &value) == I2C_OK && !value,
        "interrupt line: a quiet line saves the read");
    for (i = 0; i < 50; i++) ReadBesideLine(&target, empty, sizeof(empty));
    chk(target.IntReady, "interrupt line: an idle device keeps its line");
    for (n = 0; n < 10; n++) {
        for (i = 1; i < LINE_MISSES; i++) ReadBesideLine(&target, report, sizeof(report));
        g_line_level = 0;
        if (I2cControllerBus.Gpio(&target, I2C_GPIO_INTERRUPT, &value) != I2C_OK || !value) break;
        g_line_level = 1;
    }
    chk(n == 10 && target.IntReady, "interrupt line: a line that answers now and then is kept");
    for (n = 0; n < 10; n++) {
        for (i = 1; i < LINE_MISSES; i++) ReadBesideLine(&target, report, sizeof(report));
        ReadBesideLine(&target, empty, sizeof(empty));
    }
    chk(target.IntReady, "interrupt line: single reports that beat the line do not add up");
    for (i = 0; i < LINE_MISSES; i++) ReadBesideLine(&target, report, sizeof(report));
    chk(!target.IntReady && I2cControllerBus.Gpio(&target, I2C_GPIO_INTERRUPT, &value) == I2C_NO_TARGET,
        "interrupt line: reports without the line end its use, every poll then reads");
    g_line_level = -1;
    BusRunning = BusAwake = FALSE;
}

int main(void)
{
    g_dw_dead = 0;
    g_pm_state = 0;
    g_cmd = 0x0002;
    g_bar = 0x90000004UL;
    g_bar_hi = 0;

    g_probe_order = 1;
    g_reset_held = 1;
    g_power_step = 1;
    /* one Bay Trail LPSS controller, one device at 2Ch */
    I2cPciProbe(0, 0x1F, 0, 0x0F418086UL, 0x0C8000UL);
    chk(CountCtrls() == 1, "probe: one DesignWare controller");
    chk(g_dw[0x804 / 4] == 3, "probe: LPSS private reset applied (0x804 = 3)");
    NCand = 1;
    Cands[0].Addr = 0x2C;
    Cands[0].FromAml = Cands[0].HasRst = 1;
    Cands[0].RstActiveLow = 2;
    Cands[0].Regs[0] = 1;
    Cands[0].NRegs = 1;
    strcpy(Ctrls[0]->AcpiName, "I2C0");
    strcpy(Ctrls[0]->ControllerPath, "I2C0");
    strcpy(Cands[0].Ctrl, "I2C0");
    strcpy(Cands[0].CtrlPath, "I2C0");
    strcpy(Cands[0].Path, "TPD0");
    g_ready_delay = 250;
    g_method_delay = 201;
    I2cHidInit();
    chk(CountHids() == 1 && g_desc_at - g_reset_released >= 250 &&
        g_desc_at - g_reset_released < 255 && g_desc_at == g_ack_at,
        "probe: a pad ready after 250 ms attaches at the first ACK");
    g_method_delay = 0;
    chk(g_power_step == 6 && g_gpio_calls == 2 && g_bad_gpio_level == 0,
        "probe: controller setup and power precede reset GPIO and device power");
    chk(!g_reset_held && g_reads_in_reset == 0, "probe: a pad held in reset receives its first read after release");
    if (ClientCount != 1) return 1;
    g_probe_order = 0;
    chk(CountHids() == 1 && ActiveClients == 1, "init: claimed PCI controller attaches HID with an empty ownership list");
    {
        int sleeps = g_sleep_commands, offs = g_device_power_offs;

        I2cHidSuspend();
        chk(g_sleep_commands == sleeps + 1 && g_device_power_offs == offs + 1 &&
            g_sleep_at_ps3 == g_sleep_commands, "NT suspend sends SET_POWER sleep before HID _PS3");
    }
    chk(ActiveClients == 0 && BusReferences == 2, "suspend retains the open target");
    chk(CountHids() == 1, "suspend: device kept");
    g_power_step = g_hid_desc_reads = 0;
    g_acpi_off = g_ctrl_off = 1;
    g_dw[0x804 / 4] = 0;
    I2cHidResume();
    chk(g_power_step == 5 && !g_acpi_off, "resume: controller power and setup precede the GPIO pulse and device power");
    chk(g_unpowered_mmio == 0, "resume: no controller MMIO before ACPI power");
    chk(g_hid_desc_reads == 1 && ClientCount == 1,
        "resume: descriptor reread before reactivating the target");
    chk(CountHids() == 1 && ActiveClients == 1, "resume: device set up again");
    chk(g_desc_at - g_reset_released == 250 && g_desc_at == g_ack_at, "resume: a pad ready after 250 ms keeps its HID");
    g_ready_delay = 0;
    chk(g_dw[0x804 / 4] == 3, "resume: LPSS private reset restored");
    /* a device that no longer answers on wake is removed */
    I2cHidSuspend();
    g_dw_dead = 1;
    {
        int offs = g_device_power_offs, pulses = g_gpio_calls;
        I2cHidResume();
        chk(g_power_off_at - g_reset_released == 300 && g_now == g_power_off_at,
            "resume: a silent pad uses the full 300 ms window");
        chk(g_device_power_offs == offs + 1 && g_gpio_calls == pulses + 3 && g_reset_held,
            "resume: a silent pad is powered down and put back in reset once");
    }
    chk(CountHids() == 0 && ActiveClients == 0 && BusReferences == 1,
        "resume: silent device removed and its bus reference released");
    chk(CountCtrls() == 1, "resume: the controller stays");

    /* a controller left in D3 with its decoding off across sleep: resume must
       put it back in D0 and re-enable decoding before its first MMIO access,
       so the LPSS private reset reaches it */
    g_dw[0x804 / 4] = 0;                        /* the private reset is lost */
    g_bar = 0xFFFFFFFFUL;
    g_bar_hi = 0xFFFFFFFFUL;
    g_pm_state = 3;                             /* D3hot */
    g_cmd = 0;                                  /* memory decoding off */
    I2cHidResume();
    chk(g_bar == 0x90000004UL && g_bar_hi == 0, "resume: both dwords of a cleared 64-bit BAR restored");
    chk(g_pm_state == 0 && (g_cmd & 0x0002) == 0x0002, "resume: D0 and decoding restored");
    chk(g_dw[0x804 / 4] == 3, "resume: private reset applied after D0 and decoding");

    g_dw_dead = 0;
    I2cHidInit();
    chk(ClientCount == 1 && ActiveClients == 1, "stuck BAR: starts with a live HID");
    I2cHidSuspend();
    chk(ActiveClients == 0, "stuck BAR: client has suspended its target");
    g_bar = 0;
    g_bar_hi = 0xFFFFFFFFUL;
    g_cmd = 0x0106;
    g_bar_stuck = 1;
    {
        int before = g_mmio;
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_mmio == before, "resume: stuck BAR blocks stale MMIO access");
        chk(ClientCount == 1 && ActiveClients == 0,
            "stuck BAR: wake keeps the suspended HID without recreating input");
        chk(g_cmd == 0x0106 && g_bar == 0 && g_bar_hi == 0xFFFFFFFFUL,
            "resume: failed BAR restoration puts the changed high dword and PCI command back");
    }

    {
        int before = g_mmio;
        Ctrls[0]->Gone = FALSE;
        g_bar_stuck = 0;
        g_bar_hi_stuck = 1;
        g_bar = 0;
        g_bar_hi = 0xFFFFFFFFUL;
        g_cmd = 0x0106;
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_mmio == before && g_cmd == 0x0106 &&
            g_bar == 0 && g_bar_hi == 0xFFFFFFFFUL,
            "resume: stuck high dword rolls back the restored low dword");
        g_bar_hi_stuck = 0;
    }

    {
        int writes = g_pci_writes;
        Ctrls[0]->Gone = FALSE;
        g_bar = 0x91000004UL;
        g_bar_hi = 1;
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_bar == 0x91000004UL && g_bar_hi == 1 && g_pci_writes == writes,
            "resume: reassigned 64-bit BAR and PCI command left alone");
    }

    {
        int before = g_mmio;
        g_bar = 0x90000004UL;
        g_bar_stuck = 0;
        g_bar_hi = 0;
        Ctrls[0]->Gone = FALSE;
        g_pm_state = 3;
        g_refuse_d0 = 1;
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_mmio == before, "resume: refused D0 prevents MMIO");
        g_refuse_d0 = 0;
        Ctrls[0]->Gone = FALSE;
        g_cmd = 0;
        g_refuse_mem = 1;
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_mmio == before && g_cmd == 0,
            "resume: refused memory decoding prevents MMIO and preserves PCI command");
        Ctrls[0]->Gone = FALSE;
        g_bar = 0;
        g_bar_hi = 0xFFFFFFFFUL;
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_mmio == before && g_cmd == 0 &&
            g_bar == 0 && g_bar_hi == 0xFFFFFFFFUL,
            "resume: failed command enable rolls back both restored BAR dwords");
        g_refuse_mem = 0;
        g_ignore_old_bit = 1;
        g_cmd = 0x0100;
        g_cmd_written = 0;
        Ctrls[0]->Gone = FALSE;
        I2cHidResume();
        chk(g_cmd_written == 0x0102, "resume: command write preserves the old bits");
        chk(!Ctrls[0]->Gone && g_mmio > before && g_cmd == 2,
            "resume: an unrelated old command bit need not read back");
        g_ignore_old_bit = 0;
        chk(ClientCount == 1 && ActiveClients == 1,
            "resume: the kept HID reactivates after controller recovery");
    }

    I2cHidSuspend();
    Ctrls[0]->Gone = FALSE;
    g_bad_type = 1;
    I2cHidResume();
    chk(Ctrls[0]->Gone, "resume: invalid DesignWare component ID marks controller gone");

    g_bad_type = 0;
    {
        int methods = g_power_calls;
        I2cHidResume();
        chk(!Ctrls[0]->Gone && g_power_calls == methods + 2,
            "resume: a failed controller is powered and retried on the next wake");
    }
    I2cHidInit();
    chk(ClientCount == 1 && ActiveClients == 1, "gone controller: starts with a live HID");
    I2cHidSuspend();
    g_bad_type = 1;
    {
        int methods = g_power_calls;
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_power_calls == methods + 1,
            "resume: first failure marks the controller gone");
        I2cHidResume();
        chk(Ctrls[0]->Gone && g_power_calls == methods + 2,
            "resume: a second wake can still fail");
    }
    g_bad_type = 0;
    {
        I2cHidSuspend(); /* the second failed wake left the HID suspended */
        chk(ClientCount == 1 && ActiveClients == 0, "gone controller: another suspend keeps the input count clear");
        I2cHidResume();
        chk(ClientCount == 1 && ActiveClients == 1,
            "gone controller: the target reactivates after two failed wakes");
    }
    {
        int calls, writes, power_offs;

        I2cHidSuspend();
        g_cmd = 0;
        g_refuse_mem = 1;
        power_offs = g_ctrl_power_offs;
        I2cHidResume();
        chk(g_ctrl_power_offs == power_offs + 1,
            "worker recovery: failed decode runs the controller power-down method");
        calls = g_hid_desc_reads;
        writes = g_pci_writes;
        I2cControllerService();
        I2cHidService();
        chk(Ctrls[0]->Gone && g_pci_writes == writes,
            "worker recovery: no retry or input restart before the backoff");
        OsSleepMs(250);
        I2cControllerService();
        I2cHidService();
        chk(Ctrls[0]->Gone && g_pci_writes > writes && g_hid_desc_reads == calls,
            "worker recovery: failed decode is retried before HID access");
        g_refuse_mem = 0;
        OsSleepMs(250);
        I2cControllerService();
        I2cHidService();
        chk(!Ctrls[0]->Gone && ActiveClients == 1 &&
            g_hid_desc_reads == calls + 1,
            "worker recovery: the target reactivates once decode is restored");

    }
    {
        TEST_I2C_CLIENT *second;
        UCHAR data[4];
        int calls, reads, second_reads;

        chk(ClientCount == 1, "shared controller: starts with one retained target");
        if (ClientCount != 1) goto result;
        g_second_pad = 1;
        Cands[1] = Cands[0];
        Cands[1].Addr = 0x2D;
        Cands[1].FromAml = FALSE;
        NCand = 2;
        chk(TestOpen(0, 1, 0x2D) && ClientCount == 2 && BusReferences == 3,
            "shared controller: both open targets hold references");
        if (ClientCount != 2) goto result;
        second = Clients[1];
        calls = g_ctrl_power_calls;
        reads = g_hid_desc_reads;
        second_reads = g_second_desc_reads;
        chk(Bus->Poll(second->Target, I2C_POLL_START, data, sizeof(data)) == I2C_PENDING &&
            Ctrls[0]->Owner == second->Target, "shared controller: second target starts a read");
        chk(Bus->Poll(second->Target, I2C_POLL_DRAIN, NULL, 0) == I2C_IDLE &&
            !Ctrls[0]->Busy && Ctrls[0]->Owner == NULL,
            "shared controller: polling drain releases the pending read");
        I2cHidClientSuspend();
        chk(Bus->Poll(second->Target, I2C_POLL_START, data, sizeof(data)) == I2C_PENDING &&
            Ctrls[0]->Busy && Ctrls[0]->Owner == second->Target,
            "shared controller: a second read is pending at controller suspend");
        I2cControllerSuspend();
        chk(!Ctrls[0]->Busy && Ctrls[0]->Owner == NULL && BusReferences == 3,
            "shared controller: controller suspend drains the read and keeps both target references");
        I2cHidResume();
        chk(g_ctrl_power_calls == calls + 1,
            "shared controller: resume powers the controller once");
        chk(g_hid_desc_reads == reads + 2 && g_second_desc_reads == second_reads + 1 &&
            ClientCount == 2 && ActiveClients == 2,
            "shared controller: resume rereads both descriptors and adds both targets");
        if (ClientCount != 2) goto result;
        chk(Bus->Read(Clients[0]->Target, FALSE, data, 1) == I2C_OK &&
            Bus->Read(second->Target, FALSE, data, 1) == I2C_OK,
            "shared controller: both targets complete I/O after wake");
        I2cHidSuspend();
        g_second_pad = 0;
        if (ClientCount == 2 && Clients[1] == second) {
            Clients[--ClientCount] = NULL;
            CloseClient(second);
        }
        NCand = 1;
    }

    {
        int retry, writes;

        g_cmd = 0;
        g_refuse_mem = 1;
        I2cHidResume();
        for (retry = 0; retry < WAKE_RETRIES; retry++) {
            OsSleepMs(250);
            I2cControllerService();
            I2cHidService();
        }
        writes = g_pci_writes;
        OsSleepMs(250);
        I2cControllerService();
        I2cHidService();
        chk(Ctrls[0]->Gone && Ctrls[0]->WakeRetries == 0 && g_pci_writes == writes &&
            ClientCount == 0 && ActiveClients == 0,
            "worker recovery: retries stop after the limit and release the suspended HID");
        chk(BusReferences == 1, "worker recovery: only the legacy adapter reference remains");
    }

    {
        int frees = g_aml_frees, pulses = g_gpio_calls, offs = g_device_power_offs;
        DW_CTRL *ctrl = Ctrls[0];
        I2C_CAND present = Cands[0];

        g_block_candidate = 1;
        RunOptionalMethod(ctrl, "DENY", "_PS0");
        chk(g_aml_frees == frees + 1, "a blocked optional method has one result owner");
        g_refuse_mem = 0;
        g_cmd = 2;
        ctrl->Gone = FALSE;
        NCand = 2;
        Cands[0] = Cands[1] = present;
        Cands[0].Addr = 0x2D;
        g_method_delay = 201;
        Cands[0].HasInt = TRUE;
        strcpy(Cands[0].Path, "NACK");
        I2cHidInit();
        chk(g_power_off_elapsed == 300,
            "probe: a silent pad uses the full 300 ms from reset release");
        g_method_delay = 0;
        chk(g_device_power_offs == offs + 1 && g_gpio_calls == pulses + 5 &&
            BusReferences == 2,
            "an absent prepared candidate powers down, reasserts reset and clears both pins");
        chk(ClientCount == 1 && Clients[0]->Addr == 0x2C,
            "a later candidate attaches after the prepared candidate NACKs");
        I2cHidSuspend();
        while (ClientCount) CloseClient(Clients[--ClientCount]);
        strcpy(Cands[0].Path, "DENY");
        I2cHidInit();
        {
            I2C_TARGET *target;
            I2C_TARGET_INFO info;

            chk(Bus->Open(0, 0, 0x2D, &target, &info) == I2C_OK && target != NULL && info.Address == 0x2D &&
                Bus->Evaluate(target, I2C_PS0, NULL) == I2C_OK,
                "a refused _PS0 leaves the address usable");
            if (target != NULL) Bus->Close(target);
            chk(Bus->Open(0, 1, 0x2C, &target, &info) == I2C_OK &&
                target != NULL && info.Address == 0x2C,
                "the later explicit address still opens");
            if (target != NULL) Bus->Close(target);
        }
        {
            int sleeps = g_sleep_commands, offs = g_device_power_offs;

            I2cHidStop();
            chk(g_sleep_commands == sleeps + 1 && g_device_power_offs == offs + 1 &&
                g_sleep_at_ps3 == g_sleep_commands && !ClientCount && !ActiveClients,
                "NT stop sends SET_POWER sleep before HID _PS3 and frees the HID");
        }
        NCand = 0;
        g_reset_released = g_now;
        g_ready_delay = 250;
        I2cHidInit();
        chk(ClientCount == 1 && Clients[0]->Addr == 0x2C && g_ack_at - g_reset_released == 250,
            "fallback: a late-ACKing pad is found at a usual address");
        I2cHidShutdown();
    }
    TestLine();

result:
    printf("RESULT ti2cpm %s (%d checks)\n", fails ? "FAIL" : "PASS", checks);
    return fails ? 1 : 0;
}
