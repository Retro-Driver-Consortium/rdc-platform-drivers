/* Bus client fixture for controller tests. Owns targets across suspend and
 * retries only while the provider reports I2C_NOT_READY. */
#include "i2chid.h"

#define PRESENCE_TIMEOUT_MS 300
#define PRESENCE_RETRY_MS 5

#define TEST_SET_POWER 8
#define TEST_POWER_SLEEP 1

typedef struct {
    I2C_TARGET *Target;
    int Controller;
    UCHAR Addr;
    USHORT DescReg, CmdReg;
    BOOLEAN Active, ResumePending;
} TEST_I2C_CLIENT;

static const I2C_BUS *Bus;
static TEST_I2C_CLIENT *Clients[16];
static int ClientCount, ActiveClients;

ULONG UsbPollWantMs;

static BOOLEAN DescOk(const UCHAR *d)
{
    return (BOOLEAN)(d[0] == 30 && d[1] == 0 && d[2] == 0 && d[3] == 1);
}

static int PulseReset(I2C_TARGET *Target, ULONG *Released)
{
    int r = Bus->Gpio(Target, I2C_GPIO_RESET_ASSERT, NULL);

    if (r == I2C_NO_TARGET) {
        *Released = OsTimeMs();
        return I2C_OK;
    }
    if (r != I2C_OK) return r;
    OsSleepMs(5);
    r = Bus->Gpio(Target, I2C_GPIO_RESET_RELEASE, NULL);
    *Released = OsTimeMs();
    if (r == I2C_OK) OsSleepMs(10);
    return r;
}

static void PowerDown(I2C_TARGET *Target)
{
    Bus->Gpio(Target, I2C_GPIO_RESET_ASSERT, NULL);
    Bus->Evaluate(Target, I2C_PS3, NULL);
}

static int PowerUp(I2C_TARGET *Target, BOOLEAN Init, ULONG *Start)
{
    int r = PulseReset(Target, Start);

    if (r != I2C_OK) return r;
    if (Init) {
        r = Bus->Evaluate(Target, I2C_INI, NULL);
        if (r != I2C_OK && r != I2C_NO_TARGET) {
            PowerDown(Target);
            return r;
        }
    }
    r = Bus->Evaluate(Target, I2C_PS0, NULL);
    if (r == I2C_DENIED) {
        if (Init) PowerDown(Target);
        else Bus->Gpio(Target, I2C_GPIO_RESET_ASSERT, NULL);
    }
    if (r != I2C_OK && r != I2C_NO_TARGET) return r;
    if (Bus->Gpio(Target, I2C_GPIO_HAS_RESET, NULL) == I2C_NO_TARGET)
        *Start = OsTimeMs();
    return I2C_OK;
}

/* Discovery and worker recovery poll for the first ACK after reset. */
static int WaitForPresence(I2C_TARGET *Target, ULONG Start)
{
    ULONG elapsed = OsTimeMs() - Start;
    UCHAR b;

    while (elapsed <= PRESENCE_TIMEOUT_MS) {
        int r = Bus->Read(Target, FALSE, &b, 1);
        if (r == I2C_OK || r == I2C_NOT_READY) return r;
        elapsed = OsTimeMs() - Start;
        if (elapsed >= PRESENCE_TIMEOUT_MS) break;
        OsSleepMs(PRESENCE_TIMEOUT_MS - elapsed < PRESENCE_RETRY_MS ?
                  PRESENCE_TIMEOUT_MS - elapsed : PRESENCE_RETRY_MS);
        elapsed = OsTimeMs() - Start;
    }
    return I2C_TIMEOUT;
}


static int TestDescriptor(TEST_I2C_CLIENT *client, USHORT reg)
{
    UCHAR cmd[2], desc[30];
    int status;

    cmd[0] = (UCHAR)reg;
    cmd[1] = (UCHAR)(reg >> 8);
    status = Bus->WriteRead(client->Target, FALSE, cmd, sizeof(cmd), desc, sizeof(desc));
    if (status != I2C_OK) return status;
    if (!DescOk(desc)) return I2C_ERR;
    client->DescReg = reg;
    client->CmdReg = (USHORT)(desc[16] | (desc[17] << 8));
    return I2C_OK;
}

static void TestSleep(TEST_I2C_CLIENT *client)
{
    UCHAR cmd[4];

    if (!client->Active) return;
    Bus->Poll(client->Target, I2C_POLL_DRAIN, NULL, 0);
    cmd[0] = (UCHAR)client->CmdReg;
    cmd[1] = (UCHAR)(client->CmdReg >> 8);
    cmd[2] = TEST_POWER_SLEEP;
    cmd[3] = TEST_SET_POWER;
    Bus->Write(client->Target, cmd, sizeof(cmd));
    Bus->Evaluate(client->Target, I2C_PS3, NULL);
    client->Active = FALSE;
    ActiveClients--;
}

static void CloseClient(TEST_I2C_CLIENT *client)
{
    TestSleep(client);
    Bus->Close(client->Target);
    OsFree(client);
}

static BOOLEAN TestAttached(int controller, UCHAR address)
{
    int i;

    for (i = 0; i < ClientCount; i++)
        if (Clients[i]->Controller == controller && Clients[i]->Addr == address) return TRUE;
    return FALSE;
}

static BOOLEAN TestOpen(int controller, int candidate, UCHAR address)
{
    static const USHORT defaults[] = {0x20, 1, 0};
    TEST_I2C_CLIENT client = {0}, *saved;
    I2C_TARGET_INFO info;
    ULONG start, i, count;
    int status;
    BOOLEAN done = FALSE;

    if (candidate == I2C_FALLBACK && TestAttached(controller, address)) return TRUE;
    if (Bus->Open(controller, candidate, address, &client.Target, &info) != I2C_OK) return FALSE;
    client.Controller = controller;
    client.Addr = info.Address;
    status = PowerUp(client.Target, TRUE, &start);
    if (status == I2C_OK) {
        status = WaitForPresence(client.Target, start);
        if (status != I2C_OK) PowerDown(client.Target);
    }
    if (status == I2C_OK) {
        if (TestAttached(controller, info.Address)) {
            Bus->Close(client.Target);
            return TRUE;
        }
        count = info.RegisterCount + (candidate == I2C_FALLBACK ? 2 : 3);
        for (i = 0; i < count; i++) {
            USHORT reg = i < info.RegisterCount ? info.Registers[i] : defaults[i - info.RegisterCount];

            status = TestDescriptor(&client, reg);
            if (status == I2C_OK || status == I2C_NOT_READY) break;
        }
        done = (BOOLEAN)(status == I2C_OK);
    }
    if (done && ClientCount < sizeof(Clients) / sizeof(Clients[0])) {
        saved = (TEST_I2C_CLIENT *)OsAlloc(sizeof(*saved));
        if (saved != NULL) {
            *saved = client;
            saved->Active = TRUE;
            Clients[ClientCount++] = saved;
            ActiveClients++;
            Bus->Attached(client.Target);
            return TRUE;
        }
    }
    Bus->Close(client.Target);
    return FALSE;
}

int I2cHidStart(const I2C_BUS *interface)
{
    static const UCHAR addresses[] = {0x2C, 0x15, 0x2A, 0x10, 0x14, 0x5D, 0x38, 0x24, 0x4B};
    int controllers, candidates, controller, candidate, status;
    BOOLEAN fallback;
    ULONG i;

    status = interface->Inventory(&controllers, &candidates, &fallback);
    if (status != I2C_OK) return status;
    Bus = interface;
    for (candidate = 0; candidate < candidates; candidate++)
        for (controller = 0; controller < controllers; controller++)
            if (TestOpen(controller, candidate, 0)) break;
    if (fallback)
        for (controller = 0; controller < controllers; controller++)
            for (i = 0; i < sizeof(addresses); i++)
                TestOpen(controller, I2C_FALLBACK, addresses[i]);
    return I2C_OK;
}

static void RetryClients(void)
{
    int i = 0, status;
    ULONG start;

    while (i < ClientCount) {
        TEST_I2C_CLIENT *client = Clients[i];

        if (!client->ResumePending) {
            i++;
            continue;
        }
        status = Bus->State(client->Target);
        if (status == I2C_OK) status = PowerUp(client->Target, FALSE, &start);
        if (status == I2C_OK) {
            status = WaitForPresence(client->Target, start);
            if (status == I2C_TIMEOUT) PowerDown(client->Target);
        }
        if (status == I2C_OK) status = TestDescriptor(client, client->DescReg);
        if (status == I2C_OK) {
            client->Active = TRUE;
            client->ResumePending = FALSE;
            ActiveClients++;
        }
        if (status == I2C_OK || status == I2C_NOT_READY) i++;
        else {
            CloseClient(client);
            ClientCount--;
            memmove(Clients + i, Clients + i + 1, (size_t)(ClientCount - i) * sizeof(Clients[0]));
        }
    }
}

void I2cHidService(void)
{
    int i;
    UCHAR bytes[4];

    RetryClients();
    UsbPollWantMs = ActiveClients ? 8 : 0;
    for (i = 0; i < ClientCount; i++) {
        TEST_I2C_CLIENT *client = Clients[i];
        int status;

        if (!client->Active || Bus->State(client->Target) != I2C_OK) continue;
        status = Bus->Poll(client->Target, I2C_POLL_COLLECT, bytes, sizeof(bytes));
        if (status != I2C_PENDING)
            status = Bus->Poll(client->Target, I2C_POLL_START, bytes, sizeof(bytes));
        if (status == I2C_PENDING) UsbPollWantMs = 2;
    }
}

void I2cHidClientSuspend(void)
{
    int i;

    for (i = 0; i < ClientCount; i++) TestSleep(Clients[i]);
    UsbPollWantMs = 0;
}

void I2cHidClientResume(void)
{
    int i;

    for (i = 0; i < ClientCount; i++)
        if (!Clients[i]->Active) Clients[i]->ResumePending = TRUE;
    RetryClients();
}

void I2cHidStop(void)
{
    while (ClientCount) CloseClient(Clients[--ClientCount]);
    UsbPollWantMs = 0;
    Bus = NULL;
}

int I2cHidDescribeDevice(int index, char *buf, int size)
{
    if (index < 0 || index >= ClientCount) return 0;
    return UsbFormat(buf, size, "test I2C target %02x", Clients[index]->Addr);
}

BOOLEAN I2cHidDeviceInfo(int index, UCHAR *kind, char *name, int namesize,
                         char *detail, int detailsize)
{
    if (!I2cHidDescribeDevice(index, name, namesize)) return FALSE;
    *kind = 2;
    if (detailsize > 0) *detail = 0;
    return TRUE;
}
