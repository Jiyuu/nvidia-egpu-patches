#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "class/clc57d.h"
#include "nvkms-dma.h"
#include "nvkms-evo3.h"

#define SENTINEL 0xfeedfaceU

static NvU32 storage[12];
static NvU32 registers[2];
static NvU32 notifier;
static NVDevEvoRec device;
static NVEvoChannel channel;
static NVDispEvoRec display;
static NvBool disconnected;
static NvBool disconnectOnTimeout;
static NvBool recoverOnTimeout;
static NvBool disconnectOnBadRead;
static NvBool disconnectOnYield;
static NvBool recoverOnYield;
static unsigned int lossChecks;
static unsigned int timeoutLogs;
static NvU64 now;

/* Here the PCI predicate is driven by the test, independently of GET. */
NvBool nvEvoIsGpuLost(NVDevEvoPtr dev)
{
    lossChecks++;
    /* The reserve and wait checks run before the first GET read. */
    if (disconnected || (disconnectOnBadRead && lossChecks >= 4)) {
        dev->gpuLost = TRUE;
    }
    return dev->gpuLost;
}

NvU64 nvkms_get_usec(void)
{
    return ++now * 1000000;
}

void nvkms_yield(void)
{
    assert(now < 60);
    if (disconnectOnYield) {
        disconnected = TRUE;
    }
    if (recoverOnYield) {
        registers[NVC57D_GET / sizeof(NvU32)] = 0;
    }
}

void nvEvoLogDev(const NVDevEvoRec *dev, NVEvoLogType level, const char *fmt, ...)
{
    timeoutLogs++;
    if (disconnectOnTimeout) {
        disconnected = TRUE;
    }
    if (recoverOnTimeout && timeoutLogs == 6) {
        registers[NVC57D_GET / sizeof(NvU32)] = 0;
    }
}

void nvEvoLogDisp(const NVDispEvoRec *disp, NVEvoLogType level, const char *fmt, ...)
{
    assert(!"unexpected notifier timeout recovery");
}

static void Reset(void)
{
    for (unsigned int i = 0; i < ARRAY_LEN(storage); i++) {
        storage[i] = SENTINEL;
    }
    memset(&channel, 0, sizeof(channel));
    memset(registers, 0, sizeof(registers));
    device.core = &channel;
    device.gpuLost = FALSE;
    disconnected = FALSE;
    disconnectOnTimeout = FALSE;
    recoverOnTimeout = FALSE;
    disconnectOnBadRead = FALSE;
    disconnectOnYield = FALSE;
    recoverOnYield = FALSE;
    lossChecks = 0;
    timeoutLogs = 0;
    now = 0;

    display.pDevEvo = &device;
    channel.pb.pDevEvo = &device;
    channel.pb.base = storage;
    channel.pb.buffer = storage;
    channel.pb.control = registers;
    /* Seven usable dwords, one ring jump slot, then the canary. */
    channel.pb.offset_max = 7 * sizeof(NvU32);
    channel.notifierDma.cpuAddress = &notifier;
    notifier = 0;
}

static void CheckCanary(unsigned int firstWord)
{
    for (unsigned int i = firstWord; i < ARRAY_LEN(storage); i++) {
        assert(storage[i] == SENTINEL);
    }
}

static void RejectMethod(NVEvoChannelPtr core, NvU32 words)
{
    const NvU32 freeCount = channel.pb.fifo_free_count;
    const NvU32 put = channel.pb.put_offset;

    assert(!nvDmaSetStartEvoMethod(core, 0x80, words));
    /* HAL callers can emit payload independently and then attempt an update. */
    nvDmaSetEvoMethodData(core, 0x1234);
    nvDmaSetEvoMethodDataU64(core, 0x1122334455667788ULL);
    assert(!nvDmaSetStartEvoMethod(core, 0x84, 1));
    nvDmaSetEvoMethodData(core, 0x5678);
    assert(channel.pb.fifo_free_count == freeCount);
    assert(!nvDmaKickoffEvo(core));
    assert(channel.pb.fifo_free_count <= freeCount);
    assert(channel.pb.put_offset == put);
    assert(registers[NVC57D_PUT / sizeof(NvU32)] == put);
    CheckCanary(0);
}

static void EmitMethod(void)
{
    assert(nvDmaSetStartEvoMethod(&channel, 0x80, 2));
    nvDmaSetEvoMethodDataU64(&channel, 0x1122334455667788ULL);
    nvDmaSetEvoMethodData(&channel, 0xabad1dea);
    assert(nvDmaKickoffEvo(&channel));
    assert(storage[0] == ((2U << 18) | 0x80));
    assert(storage[1] == 0x11223344);
    assert(storage[2] == 0x55667788);
    assert(registers[NVC57D_PUT / sizeof(NvU32)] == 3 * sizeof(NvU32));
    CheckCanary(3);
}

static void RejectInterlockedUpdate(void)
{
    NVEvoUpdateState update = { };
    NvU32 windowStorage[ARRAY_LEN(storage)];
    NvU32 windowRegisters[2] = { 0, NV_U32_MAX };
    NVEvoChannel window = channel;

    memcpy(windowStorage, storage, sizeof(windowStorage));
    window.pb.base = windowStorage;
    window.pb.buffer = windowStorage;
    window.pb.control = windowRegisters;
    device.numSubDevices = 1;
    device.numWindows = 1;
    device.window[0] = &window;
    update.subdev[0].channelMask =
        DRF_DEF64(_EVO, _CHANNEL_MASK, _CORE, _ENABLE) |
        DRF_IDX_DEF64(_EVO, _CHANNEL_MASK, _WINDOW, 0, _ENABLE);
    disconnectOnYield = TRUE;

    assert(!nvEvoUpdateC3(&device, &update, TRUE));
    assert(channel.pb.put_offset == 24 && registers[NVC57D_PUT / 4] == 24);
    assert(window.pb.put_offset == 0 && windowRegisters[NVC57D_PUT / 4] == 0);
    for (unsigned int i = 0; i < ARRAY_LEN(windowStorage); i++) {
        assert(windowStorage[i] == SENTINEL);
    }
    assert(device.gpuLost && timeoutLogs == 0);
    /* The core PUT preceded loss; the failed window reservation wrote nothing. */
    CheckCanary(6);
}

int main(void)
{
    Reset();
    channel.pb.fifo_free_count = 1;
    RejectMethod(device.core, 7);

    Reset();
    registers[NVC57D_GET / sizeof(NvU32)] = NV_U32_MAX;
    recoverOnYield = TRUE;
    EmitMethod();
    assert(now == 1 && timeoutLogs == 0 && !device.gpuLost);

    Reset();
    channel.pb.put_offset = channel.pb.offset_max - sizeof(NvU32);
    channel.pb.buffer = storage + channel.pb.put_offset / sizeof(NvU32);
    registers[NVC57D_PUT / sizeof(NvU32)] = channel.pb.put_offset;
    registers[NVC57D_GET / sizeof(NvU32)] = NV_U32_MAX;
    disconnectOnBadRead = TRUE;
    RejectMethod(device.core, 2);
    assert(device.gpuLost);

    Reset();
    device.core = NULL;
    RejectMethod(device.core, 2);
    assert(!nvEvoWaitForCoreNotifier(&display, 0, 0, 0, 1));

    Reset();
    notifier = NV_U32_MAX;
    assert(!nvEvoIsCoreNotifierComplete(&display, 0, 0, 0, 1));
    assert(!device.gpuLost);
    notifier = 1;
    assert(nvEvoWaitForCoreNotifier(&display, 0, 0, 0, 1));

    Reset();
    /* GET is too close to advance PUT. A healthy stall logs and keeps waiting. */
    registers[NVC57D_GET / sizeof(NvU32)] = 4;
    disconnectOnTimeout = TRUE;
    RejectMethod(device.core, 2);
    assert(timeoutLogs == 1 && device.gpuLost);

    Reset();
    channel.pb.fifo_free_count = 7;
    disconnected = TRUE;
    RejectMethod(device.core, 2);
    assert(device.gpuLost);

    Reset();
    registers[NVC57D_GET / sizeof(NvU32)] = 4;
    recoverOnTimeout = TRUE;
    EmitMethod();
    assert(timeoutLogs == 6 && !device.gpuLost);

    Reset();
    RejectInterlockedUpdate();

    puts("T1 DMA canary passed");
    return 0;
}
