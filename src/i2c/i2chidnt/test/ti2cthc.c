/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ti2cthc.c - a Touch Host Controller in the controller table and the bus
 * table: i2cctrl.c as the amd64 image has it, with thc.c counted, not run.
 */
#define PLAT_THC
#define PLAT_I2C_WDM
#define I2C_BUS_FIXTURE
#ifndef MAXULONG
#define MAXULONG 0xFFFFFFFFUL
#endif
/* locks that count: who holds what when thc.c is called */
#define I2C_MUTEX           int
#define LOCK_INIT(lock)     ((lock) = 0)
#define ACQUIRE(lock)       ((lock)++)
#define RELEASE(lock)       ((lock)--)
#include "usbos.h"
#include "aml.h"
static int BusTestGpioLevel;
static void BusTestDataWrite(void) { }
static BOOLEAN BusTestAml(const char *path, const char *method, AML_VAL *out);
#include "i2c_test_hw.inc"

static BOOLEAN g_route = TRUE, g_dsm = TRUE, g_icrs = TRUE, g_isub = TRUE, g_data = TRUE;

static BOOLEAN BusTestAml(const char *path, const char *method, AML_VAL *out)
{
    BOOLEAN icrs = (BOOLEAN)!strcmp(method, "ICRS");

    if (strcmp(path, "TPD0")) return FALSE;
    if (!strcmp(method, "_DSM") && g_dsm) {
        out->Kind = AMLV_INT;
        out->Int = 0x20;
    } else if ((icrs && g_icrs) || (!strcmp(method, "ISUB") && g_isub)) {
        out->Kind = AMLV_BUF;
        out->Len = icrs ? 12 : 145;
        out->Buf = (UCHAR *)OsAlloc(out->Len);
    }
    return TRUE;
}

int ThcTestAcpi(void) { return 1; }
const char *ThcTestPath(void) { return g_route ? "TPD0" : ""; }

/* ---- thc.c ---- */

struct _THC { int Unused; };
static THC Thc;
static BOOLEAN g_dead, g_lost, g_up, g_start = TRUE;
static int g_starts, g_stops, g_leaves[2], g_forgets, g_detaches, g_services, g_gone, g_drains, g_inputs;
static int g_badLock;
static USHORT g_register, g_address;
static BOOLEAN g_leaving;

/* every call but these two: with the controller's lock, and never with that of the interpreter */
static void Locked(void)
{
    if (Assigned[0].Lock != 1 || AmlLock != 0) g_badLock++;
}

BOOLEAN ThcMatch(ULONG Id) { return (BOOLEAN)(Id == 0xA8488086UL); }
THC *ThcAssign(UCHAR *Registers, ULONGLONG Base, ULONG Length, ULONG PciKey, USHORT Device, void *Pdo)
{
    (void)Registers; (void)Base; (void)Length; (void)PciKey; (void)Pdo;
    return Device == 0xA848 ? &Thc : NULL;
}
BOOLEAN ThcFirmwareCheck(USHORT Device, const UCHAR *Icrs, ULONG IcrsLength, const UCHAR *Isub, ULONG IsubLength, THC_FIRMWARE *Fw)
{
    (void)Device; (void)Icrs; (void)Isub;
    memset(Fw, 0, sizeof(*Fw));
    Fw->Address = 0x0A;
    Fw->SpeedHz = 400000;
    return (BOOLEAN)(g_data && IcrsLength == 12 && IsubLength == 145);
}
BOOLEAN ThcStart(THC *T, const THC_FIRMWARE *Fw)
{
    (void)T;
    g_starts++;
    if (Fw != NULL) {                   /* the first one, before the table is published */
        g_address = Fw->Address;
        g_register = Fw->DescriptorRegister;
    } else {
        Locked();
    }
    return g_up = (BOOLEAN)(g_start && !g_dead && !g_leaving);
}
BOOLEAN ThcStop(THC *T) { (void)T; Locked(); g_stops++; g_up = FALSE; return TRUE; }
void ThcLeave(THC *T, BOOLEAN On)
{
    (void)T;
    if (On ? Assigned[0].Lock != 0 : Assigned[0].Lock != 1) g_badLock++;
    g_leaving = On;
    g_leaves[On]++;
}
void ThcForget(THC *T) { (void)T; Locked(); g_forgets++; }
void ThcDetach(THC *T) { (void)T; Locked(); if (g_up) g_badLock++; g_detaches++; }
BOOLEAN ThcUp(const THC *T) { (void)T; return g_up; }
void ThcService(THC *T) { (void)T; Locked(); g_services++; g_up = g_start; }
BOOLEAN ThcDead(const THC *T) { (void)T; return g_dead; }
BOOLEAN ThcLost(const THC *T) { (void)T; return (BOOLEAN)(g_dead || g_lost); }
void ThcGone(THC *T) { (void)T; if (Assigned[0].Lock != 0) g_badLock++; g_dead = TRUE; g_up = FALSE; g_gone++; }
int ThcTransfer(THC *T, const UCHAR *W, ULONG Wl, UCHAR *R, ULONG Rl)
{
    (void)T; (void)W; (void)Wl; (void)R; (void)Rl;
    Locked();
    return I2C_NACK;
}
int ThcInput(THC *T, UCHAR *Buf, ULONG Len) { (void)T; (void)Buf; (void)Len; Locked(); g_inputs++; return I2C_OK; }
BOOLEAN ThcPending(THC *T) { (void)T; Locked(); return TRUE; }
void ThcDrain(THC *T) { (void)T; Locked(); g_drains++; }

static int Assign(void)
{
    NCtrl = NCand = 0;
    BusRunning = BusAwake = FALSE;
    memset(Assigned, 0, sizeof(Assigned));
    g_dead = g_lost = g_up = g_leaving = FALSE;
    g_starts = 0;
    return I2cControllerAssignThc(0xC0000000UL, (UCHAR *)g_dw, 0x8000, 0x80, 0xA848, &Thc);
}

static BOOLEAN Left(void)
{
    UCHAR address;
    BOOLEAN left;

    if (Assign() != 0) return FALSE;
    I2cControllerInit();
    left = (BOOLEAN)(!g_starts && NCand == 0 && !I2cControllerChild(0, 0, &address));
    I2cControllerShutdown();
    return left;
}

int main(void)
{
    const I2C_BUS *bus = &I2cControllerBus;
    I2C_TARGET *target, *second;
    I2C_TARGET_INFO info;
    I2C_METHOD_RESULT result;
    UCHAR address, b[8];
    BOOLEAN value = FALSE;
    int i;

    g_cmd = 2;
    g_bar = 0x90000004UL;
    chk(Assign() == 0 && !g_starts && !g_mmio, "a THC takes its place and is not touched yet");
    chk(I2cControllerAssignThc(0xC0000000UL, (UCHAR *)g_dw, 0x8000, 0x81, 0xA848, &Thc) < 0, "a second one in the same window is refused");

    g_route = FALSE;
    chk(Left(), "no ACPI device of its own: left alone");
    g_route = TRUE;
    g_dsm = FALSE;
    chk(Left(), "no _DSM: left alone");
    g_dsm = TRUE;
    g_icrs = FALSE;
    chk(Left(), "no ICRS: left alone");
    g_icrs = TRUE;
    g_isub = FALSE;
    chk(Left(), "no ISUB: left alone");
    g_isub = TRUE;
    g_data = FALSE;
    chk(Left(), "data that is refused: left alone");
    g_data = TRUE;
    g_start = FALSE;
    Assign();
    I2cControllerInit();
    chk(g_starts == 1 && NCand == 0, "a start that fails leaves no child");
    chk(bus->Open(0, 0, 0, &target, &info) != I2C_OK, "and nothing to open");
    I2cControllerService();
    chk(g_services == 0, "nor is it tried again");
    I2cControllerDeviceOff(0, TRUE);
    g_starts = 0;
    g_now += WAKE_RETRY_MS;
    I2cControllerDeviceOn(0);
    for (i = 0; i < 20; i++) {
        g_now += WAKE_RETRY_MS;
        I2cControllerService();
    }
    chk(NCand == 0 && !I2cControllerChild(0, 0, &address) && bus->Open(0, 0, 0, &target, &info) != I2C_OK && !g_mmio && !g_pci_writes,
        "nor is there a device after a sleep");
    chk(!g_badLock, "with the controller's lock there too");
    g_stops = g_forgets = g_services = g_leaves[0] = g_leaves[1] = 0;
    I2cControllerShutdown();
    g_start = TRUE;

    Assign();
    I2cControllerInit();
    chk(g_starts == 1 && g_address == 0x0A && g_register == 0x20, "one start with the firmware's data");
    chk(I2cControllerChild(0, 0, &address) && address == 0x0A, "its device becomes a PDO");
    chk(bus->Open(0, 0, 0, &target, &info) == I2C_OK && info.Address == 0x0A && info.Registers[0] == 0x20, "a client opens it");
    chk(bus->Open(0, 0, 0, &second, &info) == I2C_NO_TARGET && second == NULL, "one at a time");
    bus->Close(target);
    i = bus->Open(0, 0, 0, &target, &info);
    chk(g_drains == 1 && i == I2C_OK, "the next after the first has closed it");
    if (i != I2C_OK) return 1;
    chk(bus->Gpio(target, I2C_GPIO_INTERRUPT, &value) == I2C_OK && value && bus->Poll(target, I2C_POLL_START, b, 8) == I2C_OK &&
        g_inputs == 1 && bus->Write(target, b, 4) == I2C_NACK, "input and transfers reach it");
    chk(bus->Evaluate(target, I2C_DSM, &result) == I2C_OK && result.DescriptorRegister == 0x20 &&
        bus->Evaluate(target, I2C_CRS, &result) == I2C_OK && result.Crs.I2c[0].Addr == 0x0A &&
        bus->Evaluate(target, I2C_PS3, NULL) == I2C_OK && !g_device_power_offs, "methods are answered from what was read");
    chk(!g_mmio && !g_pci_writes, "no register of a DesignWare controller is touched");

    /* sleep and wake */
    I2cControllerDeviceOff(0, TRUE);
    chk(g_leaves[1] == 1 && g_stops == 1 && g_forgets == 1 && !g_detaches, "a sleep says so first, then stops it");
    chk(bus->State(target) == I2C_NOT_READY && bus->Write(target, b, 4) == I2C_NOT_READY, "nothing goes through meanwhile");
    g_start = FALSE;
    g_starts = 0;
    I2cControllerDeviceOn(0);
    chk(g_leaves[0] == 1 && g_starts == 1 && bus->State(target) == I2C_NOT_READY, "a wake that does not bring it back at once");
    for (i = 0; i < 20; i++) {
        g_now += WAKE_RETRY_MS;
        I2cControllerService();
    }
    chk(g_starts == 1 && g_services == 20 && bus->State(target) == I2C_NOT_READY, "the rest is left to its own rests");
    g_start = TRUE;
    I2cControllerService();
    I2cControllerService();
    chk(g_services == 21 && bus->State(target) == I2C_OK, "until it is back");
    g_up = FALSE;
    g_lost = TRUE;
    chk(bus->State(target) == I2C_WAKE_FAILED, "one that was given up");
    g_up = TRUE;
    g_lost = FALSE;
    chk(!g_badLock, "each call has the controller's lock, and none the interpreter's");

    /* a wake that brings it back at once */
    I2cControllerDeviceOff(0, TRUE);
    i = g_services;
    I2cControllerDeviceOn(0);
    chk(g_up && g_services == i && bus->State(target) == I2C_OK, "a wake at the first try");

    /* removal */
    I2cControllerGone(1);
    I2cControllerGone(-1);
    chk(!g_gone, "an index that is none");
    I2cControllerGone(0);
    i = g_starts;
    chk(g_gone == 1 && bus->State(target) == I2C_WAKE_FAILED && bus->Write(target, b, 4) == I2C_NOT_READY, "gone at once, without a lock");
    I2cControllerDeviceOff(0, FALSE);
    chk(g_detaches == 1 && Assigned[0].Regs == NULL, "the stop takes the registers away");
    I2cControllerDeviceOn(0);
    chk(g_starts == i && g_leaves[0] == 2, "a late wake finds nothing to start");
    i = g_drains;
    bus->Close(target);
    chk(g_drains == i && BusReferences == 0, "the target can still be closed");
    I2cControllerShutdown();

    /* dead at the wake */
    Assign();
    I2cControllerInit();
    chk(bus->Open(0, 0, 0, &target, &info) == I2C_OK, "opened again");
    I2cControllerDeviceOff(0, TRUE);
    g_dead = TRUE;
    I2cControllerDeviceOn(0);
    i = g_starts + g_services;
    for (value = 0; value < 20; value++) {
        g_now += WAKE_RETRY_MS;
        I2cControllerService();
    }
    chk(bus->State(target) == I2C_WAKE_FAILED && g_starts + g_services == i, "a dead one is not tried again");
    bus->Close(target);
    I2cControllerShutdown();
    chk(!g_badLock, "the locks again");
    printf("ti2cthc: %d checks, %d failures\n", checks, fails);
    return fails != 0;
}
