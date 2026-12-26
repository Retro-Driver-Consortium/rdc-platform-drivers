/*
 * ti2cbus.c - the bus table against the DesignWare fixture of ti2cpm.
 * Two client threads and the power thread use real passive mutexes.
 */
#include "usbos.h"
#include <stdio.h>
#include <stdlib.h>

#define WINAPI __stdcall
#define WAIT_MS 5000
#define WAIT_OBJECT_0 0
#define WAIT_TIMEOUT 258
typedef void *HANDLE;
typedef unsigned long DWORD;
typedef DWORD (WINAPI *THREAD_ROUTINE)(void *);

typedef struct _TEST_MUTEX {
    HANDLE Event;
} TEST_MUTEX;

HANDLE WINAPI CreateThread(void *, DWORD, THREAD_ROUTINE, void *, DWORD, DWORD *);
HANDLE WINAPI CreateEventA(void *, int, int, const char *);
int WINAPI SetEvent(HANDLE);
int WINAPI ResetEvent(HANDLE);
DWORD WINAPI WaitForSingleObject(HANDLE, DWORD);
int WINAPI CloseHandle(HANDLE);

typedef struct _BUS_TEST_GATE {
    HANDLE Entered, Continue;
    volatile int Armed;
} BUS_TEST_GATE;

static BUS_TEST_GATE TransferGate, ResumeGate;
static HANDLE LockAttempt, PowerAttempt;
static TEST_MUTEX *ObservedLock;
static int BusTestGpioLevel;

static void WaitFor(HANDLE event)
{
    if (WaitForSingleObject(event, WAIT_MS) != 0) {
        puts("FAIL bus fixture timed out");
        exit(1);
    }
}

static void StopAtGate(BUS_TEST_GATE *gate)
{
    if (!gate->Armed) return;
    gate->Armed = 0;
    SetEvent(gate->Entered);
    WaitFor(gate->Continue);
}

static void chk(int c, const char *what);

static void LockInit(TEST_MUTEX *lock)
{
    lock->Event = CreateEventA(NULL, 0, 1, NULL);
    if (!lock->Event) exit(1);
}

static void Acquire(TEST_MUTEX *lock)
{
    DWORD result;
    if (lock == ObservedLock) SetEvent(LockAttempt);
    result = WaitForSingleObject(lock->Event, WAIT_MS);
    if (result == WAIT_TIMEOUT) {
        chk(0, "lock acquired recursively or never released");
        return;
    }
    if (result != WAIT_OBJECT_0) chk(0, "lock wait failed");
}

static void Release(TEST_MUTEX *lock)
{
    DWORD result = WaitForSingleObject(lock->Event, 0);
    if (result == WAIT_OBJECT_0) {
        SetEvent(lock->Event);
        chk(0, "lock released twice");
        return;
    }
    if (result != WAIT_TIMEOUT || !SetEvent(lock->Event))
        chk(0, "lock release failed");
}

static void BusTestDataWrite(void);
#include "aml.h"
static BOOLEAN BusTestAml(const char *path, const char *method, AML_VAL *out);

#define I2C_MUTEX TEST_MUTEX
#define LOCK_INIT(lock) LockInit(&(lock))
#define ACQUIRE(lock) Acquire(&(lock))
#define RELEASE(lock) Release(&(lock))
#define I2C_BUS_FIXTURE
#include "i2c_test_hw.inc"

static void BusTestDataWrite(void)
{
    StopAtGate(&TransferGate);
}

static BOOLEAN BusTestAml(const char *path, const char *method, AML_VAL *out)
{
    if (!strcmp(path, "I2C0") && !strcmp(method, "_PS0")) StopAtGate(&ResumeGate);
    if (strcmp(path, "TPD0")) return FALSE;
    if (!strcmp(method, "_STA") || !strcmp(method, "_DSM")) {
        out->Kind = AMLV_INT;
        out->Int = !strcmp(method, "_STA") ? 15 : 1;
        return TRUE;
    }
    if (!strcmp(method, "_CRS")) {
        out->Kind = AMLV_BUF;
        return TRUE;
    }
    return FALSE;
}

typedef struct _REQUEST {
    const I2C_BUS *Bus;
    I2C_TARGET *Target;
    int Result;
    UCHAR Data;
} REQUEST;

static DWORD WINAPI ReadTarget(void *context)
{
    REQUEST *request = (REQUEST *)context;
    request->Result = request->Bus->Read(request->Target, FALSE, &request->Data, 1);
    return 0;
}

static DWORD WINAPI SuspendController(void *context)
{
    (void)context;
    SetEvent(PowerAttempt);
    I2cControllerSuspend();
    return 0;
}

static DWORD WINAPI ResumeController(void *context)
{
    (void)context;
    I2cControllerResume();
    return 0;
}

static HANDLE Thread(THREAD_ROUTINE Start, void *Context)
{
    HANDLE worker = CreateThread(NULL, 0, Start, Context, 0, NULL);
    if (worker == NULL) exit(1);
    return worker;
}

static void Join(HANDLE worker)
{
    WaitFor(worker);
    CloseHandle(worker);
}

static void Arm(BUS_TEST_GATE *gate)
{
    ResetEvent(gate->Entered);
    ResetEvent(gate->Continue);
    gate->Armed = 1;
}

static void GateInit(BUS_TEST_GATE *gate)
{
    gate->Entered = CreateEventA(NULL, 1, 0, NULL);
    gate->Continue = CreateEventA(NULL, 1, 0, NULL);
    if (!gate->Entered || !gate->Continue) exit(1);
}

int main(void)
{
    I2C_BUS client = I2cControllerBus;
    I2C_TARGET_INFO info;
    I2C_METHOD_RESULT value;
    I2C_TARGET *first = NULL, *second = NULL, *unavailable;
    REQUEST left, right;
    HANDLE worker, other, power;
    BOOLEAN asserted;
    UCHAR reg[] = { 1, 0 }, desc[30];
    int controllers, candidates;
    BOOLEAN fallback;

    GateInit(&TransferGate);
    GateInit(&ResumeGate);
    LockAttempt = CreateEventA(NULL, 1, 0, NULL);
    PowerAttempt = CreateEventA(NULL, 1, 0, NULL);
    if (!LockAttempt || !PowerAttempt) return 1;
    chk(I2cBusValid(&client, sizeof(client)), "client accepts current table");
    chk(!I2cBusValid(&client, sizeof(client) - 1), "client rejects a short response");
    client.Size--;
    chk(!I2cBusValid(&client, sizeof(client)), "client rejects a smaller provider table");
    client.Size++;
    client.Version++;
    chk(!I2cBusValid(&client, sizeof(client)), "client rejects a different version");
    client.Version--;
    chk(client.Inventory(&controllers, &candidates, &fallback) == I2C_NOT_READY,
        "stopped provider refuses inventory before initialization");

    g_cmd = 2;
    g_bar = 0x90000004UL;
    I2cPciProbe(0, 0x1F, 0, 0x0F418086UL, 0x0C8000UL);
    if (NCtrl != 1) return 1;
    strcpy(Ctrls[0]->AcpiName, "I2C0");
    strcpy(Ctrls[0]->ControllerPath, "I2C0");
    NCand = 1;
    Cands[0].Addr = 0x2C;
    Cands[0].Regs[0] = 1;
    Cands[0].NRegs = 1;
    Cands[0].FromAml = Cands[0].HasInt = Cands[0].HasRst = 1;
    Cands[0].IntActiveLow = Cands[0].RstActiveLow = 1;
    strcpy(Cands[0].Ctrl, "I2C0");
    strcpy(Cands[0].CtrlPath, "I2C0");
    strcpy(Cands[0].Path, "TPD0");
    I2cControllerInit();
    client.Reference();
    chk(BusReferences == 1, "table acquisition holds a provider reference");
    chk(client.Inventory(&controllers, &candidates, &fallback) == I2C_OK &&
        controllers == 1 && candidates == 1 && fallback, "client discovers an owned target");
    {
        BOOLEAN firstScan = FALSE;
        I2C_TARGET *proto = NULL;
        int after = 0;

        AmlDevCb("I2C0.PRT0", "ELAN0001", "", &firstScan);
        chk(NProto == 0 && NCand == 1, "no protocol node unless the setting asks for one");
        g_proto_nodes = 1;
        AmlDevCb("I2C0.PRT0", "ELAN0001", "", &firstScan);
        AmlDevCb("I2C0.PRT0", "ELAN0001", "", &firstScan);
        chk(NProto == 1 && ProtoFamily[0] == I2C_FAMILY_ELAN && NCand == 1 &&
            client.Inventory(&controllers, &after, &fallback) == I2C_OK && after == 1,
            "a protocol node is listed once and apart from the HID candidates");
        AmlDevCb("I2C0.PRT1", "ELAN0001", "", &firstScan);
        chk(NProto == 1, "a second node at the same address is the same device");
        chk(client.Open(0, I2C_PROTOCOL, 0, &proto, &info) == I2C_NO_TARGET,
            "an address of a HID candidate opens no protocol node");
        Protos[0].Addr = 0x10;
        chk(client.Open(0, I2C_PROTOCOL, 0, &proto, &info) == I2C_OK && info.Address == 0x10 &&
            info.RegisterCount == 0 && info.Registers[0] == I2C_FAMILY_ELAN,
            "protocol node opens with its family");
        if (proto) client.Close(proto);
        /* Another path that names the same controller, at the same address. */
        Protos[1] = Protos[0];
        ProtoFamily[1] = ProtoFamily[0];
        strcpy(Protos[1].CtrlPath, "PCI1.I2C0");
        NProto = 2;
        chk(client.Open(0, I2C_PROTOCOL + 1, 0, &proto, &info) == I2C_NO_TARGET,
            "one device for two nodes at one controller and address");
        NProto = 1;
        chk(client.Open(0, I2C_PROTOCOL + 1, 0, &proto, &info) == I2C_NO_TARGET &&
            client.Open(0, 1, 0, &proto, &info) == I2C_NO_TARGET,
            "protocol numbers and candidate numbers past the list are refused");
        chk(client.Open(0, I2C_FALLBACK, 0x10, &proto, &info) == I2C_NO_TARGET,
            "the usual-address fallback leaves a protocol node alone");
        chk(client.Open(0, I2C_FALLBACK, 0x11, &proto, &info) == I2C_OK,
            "the usual-address fallback keeps the other addresses");
        if (proto) client.Close(proto);
        chk(ProtocolFamily("", "ELAN0001") == I2C_FAMILY_ELAN &&
            ProtocolFamily("GDIX1001", "") == 0 && ProtocolFamily("PNP0C50", "") == 0,
            "protocol ids");
        NProto = 0;
    }
    chk(client.Open(0, 0, 0, &first, &info) == I2C_OK && info.Address == 0x2C &&
        client.Open(0, 0, 0, &second, &info) == I2C_OK && BusReferences == 3,
        "each opened target pins the controller provider");
    if (!first || !second) return 1;
    chk(client.Evaluate(first, I2C_STA, &value) == I2C_OK && value.Sta == 15,
        "client evaluates the target's _STA");
    chk(client.Evaluate(first, I2C_CRS, &value) == I2C_OK &&
        value.Crs.NI2c == 1 && value.Crs.I2c[0].Addr == 0x2C, "client receives a parsed _CRS");
    chk(client.Evaluate(first, I2C_DSM, &value) == I2C_OK && value.DescriptorRegister == 1,
        "client evaluates the HID descriptor _DSM");
    chk(client.Evaluate(first, I2C_PS0, NULL) == I2C_OK &&
        client.Evaluate(first, I2C_PS3, NULL) == I2C_OK && g_device_power_offs == 1,
        "client runs the target's power methods");
    chk(client.Gpio(first, I2C_GPIO_INTERRUPT, &asserted) == I2C_OK && asserted,
        "client sees an active-low interrupt asserted");
    BusTestGpioLevel = 1;
    chk(client.Gpio(first, I2C_GPIO_INTERRUPT, &asserted) == I2C_OK && !asserted,
        "client sees an active-low interrupt released");
    chk(client.Gpio(first, I2C_GPIO_RESET_ASSERT, NULL) == I2C_OK && g_reset_held,
        "client asserts the reset line");
    chk(client.Gpio(first, I2C_GPIO_RESET_RELEASE, NULL) == I2C_OK && !g_reset_held,
        "client releases the reset line");
    chk(client.Write(first, reg, sizeof(reg)) == I2C_OK, "client writes a target");
    chk(client.WriteRead(first, FALSE, reg, sizeof(reg), desc, sizeof(desc)) == I2C_OK &&
        DescOk(desc), "client uses a repeated start to read the HID descriptor");

    left.Bus = right.Bus = &client;
    left.Target = first;
    right.Target = second;
    ObservedLock = &Ctrls[0]->Lock;
    Arm(&TransferGate);
    worker = Thread(ReadTarget, &left);
    WaitFor(TransferGate.Entered);
    ResetEvent(LockAttempt);
    other = Thread(ReadTarget, &right);
    WaitFor(LockAttempt);
    chk(WaitForSingleObject(other, 0) == 258, "second transfer waits for the first on this controller");
    SetEvent(TransferGate.Continue);
    Join(worker);
    Join(other);
    chk(left.Result == I2C_OK && right.Result == I2C_OK, "both serialized reads complete");

    Arm(&TransferGate);
    worker = Thread(ReadTarget, &left);
    WaitFor(TransferGate.Entered);
    ResetEvent(LockAttempt);
    power = Thread(SuspendController, NULL);
    WaitFor(PowerAttempt);
    WaitFor(LockAttempt);
    chk(WaitForSingleObject(power, 0) == 258, "suspend waits for an active transfer");
    chk(client.Read(second, FALSE, desc, 1) == I2C_NOT_READY &&
        client.Evaluate(second, I2C_PS0, NULL) == I2C_NOT_READY &&
        client.Gpio(second, I2C_GPIO_INTERRUPT, &asserted) == I2C_NOT_READY,
        "requests made during suspend return before the active transfer ends");
    SetEvent(TransferGate.Continue);
    Join(worker);
    Join(power);
    chk(left.Result == I2C_OK && client.Read(second, FALSE, desc, 1) == I2C_NOT_READY,
        "suspended controller refuses transfers after the active read completes");
    I2cControllerResume();

    chk(I2cHidStart(&client) == I2C_OK && ClientCount == 1 && ActiveClients == 1,
        "HID client attaches through the same table");
    I2cHidClientSuspend();
    chk(BusReferences == 4, "suspended client retains its open target");
    I2cControllerSuspend();
    Arm(&ResumeGate);
    power = Thread(ResumeController, NULL);
    WaitFor(ResumeGate.Entered);
    chk(client.Read(first, FALSE, desc, 1) == I2C_NOT_READY &&
        client.Gpio(first, I2C_GPIO_RESET_ASSERT, NULL) == I2C_NOT_READY,
        "no transfer or GPIO operation starts before controller resume completes");
    I2cHidClientResume();
    I2cHidService();
    chk(ClientCount == 1 && Clients[0]->ResumePending && ActiveClients == 0,
        "HID resume retains the device while its controller is still resuming");
    SetEvent(ResumeGate.Continue);
    Join(power);
    I2cHidService();
    chk(ClientCount == 1 && !Clients[0]->ResumePending && ActiveClients == 1,
        "the next client pass restores the active target");
    chk(ClientCount == 1 && client.Read(Clients[0]->Target, FALSE, desc, 1) == I2C_OK,
        "the resumed target completes I/O through the same table");
    I2cHidStop();
    I2cControllerShutdown();
    chk(client.Read(first, FALSE, desc, 1) == I2C_NOT_READY &&
        client.Open(0, 0, 0, &unavailable, &info) == I2C_NOT_READY,
        "stopped provider refuses both old transfers and new opens");
    client.Close(second);
    client.Close(first);
    client.Release();
    chk(BusReferences == 0, "stop and close release every reference");

    CloseHandle(Ctrls[0]->Lock.Event);
    CloseHandle(AmlLock.Event);
    OsFree(Ctrls[0]);
    CloseHandle(TransferGate.Entered);
    CloseHandle(TransferGate.Continue);
    CloseHandle(ResumeGate.Entered);
    CloseHandle(ResumeGate.Continue);
    CloseHandle(LockAttempt);
    CloseHandle(PowerAttempt);
    printf("RESULT ti2cbus %s (%d checks)\n", fails ? "FAIL" : "PASS", checks);
    return fails ? 1 : 0;
}
