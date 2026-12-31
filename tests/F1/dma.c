#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "class/clc57d.h"
#include "nvkms-dma.h"
#include "nvkms-evo3.h"

enum { CORE, WINDOW, IMM, CHANNELS, RING_WORDS = 32 };
static NVDevEvoRec device;
static NVEvoSubDevRec gpu;
static NVDispEvoRec display;
static NVEvoChannel channels[CHANNELS];
static NvU32 rings[CHANNELS][RING_WORDS + 1];
static NvU32 regs[CHANNELS][2];
static NvU32 notifier;
static NvU32 recoverAfter, loseAfter, yields, usecPerYield;
static unsigned int recoveryChannel;
static NvU32 recoveryGet, recoveryNotifier;
static unsigned int getReads, notifierTimeouts;
static NvBool expectNotifierTimeout;
static NvU32 publishedPut[CHANNELS];
static NvBool consumeCorePuts;
static NvBool consumeWindowPuts;
static NvBool traceVisible;
#ifndef STOCK
static NVEvoChannelPtr failKickoff;
#endif

unsigned int TestGet(unsigned int get)
{
    getReads++;
    return get;
}

void TestPut(const void *control, NvU32 put)
{
    unsigned int i;

    for (i = 0; i < CHANNELS; i++) {
        if (control == regs[i]) {
            break;
        }
    }

    assert(i < CHANNELS);
#ifndef STOCK
    assert(!device.gpuLost && (!loseAfter || yields < loseAfter));
#endif
    if (((i == CORE && consumeCorePuts) ||
         (i == WINDOW && consumeWindowPuts)) && put != 0) {
        regs[i][NVC57D_GET / 4] = put;
    }
    printf("PUT %u %u at GET read %u, yield %u\n", i, put, getReads, yields);
    /* Include pending words on other channels to detect deferred PUTs. */
    if (traceVisible) {
        for (unsigned int channel = 0; channel < CHANNELS; channel++) {
            printf("RING %u", channel);
            for (unsigned int word = 0; word <= RING_WORDS; word++) {
                printf(" %08x", rings[channel][word]);
            }
            putchar('\n');
        }
    }
    publishedPut[i] = put;
}

#ifndef STOCK
NvBool __real_nvDmaKickoffEvo(NVEvoChannelPtr channel);

NvBool __wrap_nvDmaKickoffEvo(NVEvoChannelPtr channel)
{
    return failKickoff == channel ? FALSE : __real_nvDmaKickoffEvo(channel);
}

NvBool nvEvoIsGpuLost(NVDevEvoPtr dev)
{
    if (loseAfter && yields >= loseAfter) {
        dev->gpuLost = TRUE;
    }
    return dev->gpuLost;
}
#endif

NvU64 nvkms_get_usec(void)
{
    return yields * usecPerYield;
}

void nvkms_yield(void)
{
    assert(++yields < 100);
    if (yields == recoverAfter) {
        regs[recoveryChannel][NVC57D_GET / 4] = recoveryGet;
        notifier = recoveryNotifier;
    }
}

void nvEvoLogDev(const NVDevEvoRec *dev, NVEvoLogType level, const char *fmt, ...)
{
    assert(!"unexpected DMA timeout");
}

void nvEvoLogDisp(const NVDispEvoRec *disp, NVEvoLogType level, const char *fmt, ...)
{
    assert(expectNotifierTimeout);
    notifierTimeouts++;
}

static void Reset(void)
{
    memset(&device, 0, sizeof(device));
    memset(&gpu, 0, sizeof(gpu));
    memset(channels, 0, sizeof(channels));
    memset(regs, 0, sizeof(regs));
    memset(publishedPut, 0, sizeof(publishedPut));
    memset(rings, 0x5a, sizeof(rings));
    notifier = 0;
    yields = recoverAfter = loseAfter = 0;
    usecPerYield = 1000;
    recoveryChannel = WINDOW;
    recoveryGet = 0;
    recoveryNotifier = 1;
    getReads = notifierTimeouts = 0;
    expectNotifierTimeout = FALSE;
    consumeCorePuts = FALSE;
    consumeWindowPuts = traceVisible = FALSE;
#ifndef STOCK
    failKickoff = NULL;
#endif

    device.numSubDevices = 1;
    device.gpus = &gpu;
    device.numWindows = 1;
    device.core = &channels[CORE];
    device.window[0] = &channels[WINDOW];
    channels[WINDOW].imm.dma = &channels[IMM];
    channels[WINDOW].channelMask =
        DRF_IDX_DEF64(_EVO, _CHANNEL_MASK, _WINDOW, 0, _ENABLE);
    channels[CORE].notifierDma.cpuAddress = &notifier;
    display.pDevEvo = &device;

    for (unsigned int i = 0; i < CHANNELS; i++) {
        channels[i].pb.base = rings[i];
        channels[i].pb.buffer = rings[i];
        channels[i].pb.control = regs[i];
        channels[i].pb.pDevEvo = &device;
        channels[i].pb.offset_max = RING_WORDS * 4;
    }
}

static void StartAtTail(unsigned int words)
{
    NVDmaBufferEvoPtr pb = &channels[CORE].pb;

    pb->buffer += RING_WORDS - words;
    pb->put_offset = (RING_WORDS - words - 2) * 4;
    regs[CORE][NVC57D_PUT / 4] = pb->put_offset;
    publishedPut[CORE] = pb->put_offset;
    regs[CORE][NVC57D_GET / 4] = pb->put_offset;
    rings[CORE][pb->put_offset / 4] = (1U << 18) | 0x80;
    rings[CORE][pb->put_offset / 4 + 1] = 0x12345678;
}

static NVEvoUpdateState UpdateState(void)
{
    NVEvoUpdateState update = { };

    update.subdev[0].channelMask =
        DRF_DEF64(_EVO, _CHANNEL_MASK, _CORE, _ENABLE) |
        channels[WINDOW].channelMask;
    update.subdev[0].winImmChannelMask = channels[WINDOW].channelMask;
    update.subdev[0].winImmInterlockMask = channels[WINDOW].channelMask;
    return update;
}

static void FlipLock(NVEvoUpdateState *update, unsigned int heads)
{
    device.numHeads = heads;
    for (unsigned int head = 0; head < heads; head++) {
        gpu.headControl[head].flipLock = TRUE;
        gpu.headControl[head].flipLockPin = NV_EVO_LOCK_PIN_INTERNAL_0;
    }
    update->subdev[0].flipLockQualifyingMask = channels[WINDOW].channelMask;
}

static void SetRing(unsigned int channel, NvU32 put, NvU32 get)
{
    channels[channel].pb.buffer = rings[channel] + put / 4;
    channels[channel].pb.put_offset = put;
    regs[channel][NVC57D_PUT / 4] = put;
    publishedPut[channel] = put;
    regs[channel][NVC57D_GET / 4] = get;
}

static NvBool CheckPoll(const char *test)
{
    const NvU32 put = 32;
    NvU64 startTime = 0;
    NvBool ok;

    recoveryChannel = CORE;
    recoveryGet = put;
    SetRing(CORE, put, NV_U32_MAX);
    if (!strcmp(test, "poll-idle")) {
        recoverAfter = 1;
        ok = nvEvoPollForEmptyChannel(&channels[CORE], 0, &startTime, 1000) &&
             yields == 1 && getReads == 2;
    } else if (!strcmp(test, "poll-idle-timeout")) {
        ok = !nvEvoPollForEmptyChannel(&channels[CORE], 0, &startTime, 1000) &&
             yields == 3 && getReads == 4;
    } else {
        const NvU32 finished = NV_DISP_NOTIFIER__0_STATUS_FINISHED;
        const NvBool getFallback = !strcmp(test, "poll-notifier-get");

        if (getFallback) {
            usecPerYield = 4000000;
            recoverAfter = 3;
            recoveryNotifier = 0;
            expectNotifierTimeout = TRUE;
        } else {
            assert(!strcmp(test, "poll-notifier"));
            notifier = NV_U32_MAX;
            recoverAfter = 1;
            recoveryNotifier = finished;
        }
        /* Stock's public wait returns void. Its final status and trace
         * capture completion, including whether the GET fallback ran. */
#ifdef STOCK
        nvEvoWaitForCoreNotifier(&display, 0, 0, 1, finished);
        ok = TRUE;
#else
        ok = nvEvoWaitForCoreNotifier(&display, 0, 0, 1, finished);
#endif
        ok = ok && notifier == finished && yields == recoverAfter &&
             getReads == (getFallback ? 2 : 0) &&
             notifierTimeouts == (getFallback ? 1 : 0);
    }
#ifndef STOCK
    ok = ok && !device.gpuLost;
#endif
    printf("%s %s (GET reads %u, yields %u, notifier %u, fallback %u)\n",
           ok ? "PASS" : "FAIL", test, getReads, yields, notifier, notifierTimeouts);
    return ok;
}

static void Healthy(const char *test)
{
    NVEvoUpdateState update = UpdateState();

    traceVisible = TRUE;
    printf("CASE %s\n", test);
    if (!strcmp(test, "healthy") || !strcmp(test, "stalled-wrap")) {
        StartAtTail(5);
        if (!strcmp(test, "stalled-wrap")) {
            regs[CORE][NVC57D_GET / 4] = 0;
            consumeCorePuts = TRUE;
        }
        nvDmaSetStartEvoMethod(&channels[WINDOW], 0x80, 2);
        nvDmaSetEvoMethodDataU64(&channels[WINDOW], 0x1122334455667788ULL);
    } else if (!strcmp(test, "protected-prefix-recovery")) {
        channels[WINDOW].pb.buffer += 23;
        rings[WINDOW][0] = (22U << 18) | 0x80;
        update.subdev[0].flipTransitionWAR = channels[WINDOW].channelMask;
        consumeWindowPuts = TRUE;
    } else if (!strcmp(test, "five-core-updates")) {
        device.numSubDevices = 5;
        for (NvU32 sd = 0; sd < device.numSubDevices; sd++) {
            update.subdev[sd].channelMask =
                DRF_DEF64(_EVO, _CHANNEL_MASK, _CORE, _ENABLE);
        }
        update.subdev[0].winImmChannelMask = 0;
        update.subdev[0].winImmInterlockMask = 0;
    } else {
        recoverAfter = 2;
        recoveryGet = 32;
        if (!strcmp(test, "wrap-imm-recovery")) {
            recoveryChannel = IMM;
        } else if (!strcmp(test, "wrap-flip-lock-recovery")) {
            FlipLock(&update, 2);
            recoveryChannel = CORE;
        } else if (!strcmp(test, "wrap-flip-lock-window-recovery")) {
            FlipLock(&update, 2);
        } else if (!strcmp(test, "wrap-flip-lock-imm-recovery")) {
            FlipLock(&update, 2);
            recoveryChannel = IMM;
        } else if (!strcmp(test, "full-ring")) {
            /* Four staged words fill the tail up to the jump slot. */
            SetRing(WINDOW, 28 * 4, 0);
            channels[WINDOW].pb.buffer += 4;
            rings[WINDOW][28] = (3U << 18) | 0x80;
            rings[WINDOW][29] = 0x11223344;
            rings[WINDOW][30] = 0x55667788;
            rings[WINDOW][31] = 0x99aabbcc;
        } else if (!strcmp(test, "flip-lock-double-imm")) {
            FlipLock(&update, 2);
            /* Only the flip-lock prepass uses the window UPDATE. Both passes
             * emit an immediate UPDATE. The second one lands after the jump. */
            SetRing(IMM, 29 * 4, 16);
            recoveryChannel = IMM;
        } else if (!strcmp(test, "wrap-after-update")) {
            /* With the transition workaround, the last pair wraps after UPDATE. */
            update.subdev[0].flipTransitionWAR = channels[WINDOW].channelMask;
            SetRing(WINDOW, 23 * 4, 16);
        } else {
            assert(!strcmp(test, "wrap-window-recovery"));
        }
        if (!strcmp(test, "wrap-window-recovery") ||
            !strcmp(test, "wrap-imm-recovery") ||
            !strcmp(test, "wrap-flip-lock-recovery") ||
            !strcmp(test, "wrap-flip-lock-window-recovery") ||
            !strcmp(test, "wrap-flip-lock-imm-recovery")) {
            SetRing(recoveryChannel, 30 * 4, 16);
        }
    }
#ifdef STOCK
    nvEvoUpdateC3(&device, &update, TRUE);
#else
    assert(nvEvoUpdateC3(&device, &update, TRUE));
#endif
    for (unsigned int i = 0; i < CHANNELS; i++) {
        for (unsigned int j = 0; j <= RING_WORDS; j++) {
            printf("%u:%u %08x\n", i, j, rings[i][j]);
        }
    }
}

#ifndef STOCK
static NvBool CheckLoss(const NVEvoUpdateState *update)
{
    if (nvEvoUpdateC3(&device, update, TRUE) || !device.gpuLost ||
        yields != loseAfter) {
        return FALSE;
    }
    for (unsigned int i = 0; i < CHANNELS; i++) {
        const NvU32 put = publishedPut[i];
        const NVDmaBufferEvoPtr pb = &channels[i].pb;

        if (pb->put_offset != put || regs[i][NVC57D_PUT / 4] != put ||
            pb->buffer != rings[i] + put / 4 || pb->fifo_free_count != 0 ||
            pb->methodWordsRemaining != 0 || pb->submissionFailed) {
            return FALSE;
        }
    }
    return TRUE;
}

static NvBool Check(const char *test)
{
    NVEvoUpdateState update = UpdateState();

    if (!strcmp(test, "C1-prefix-loss")) {
        StartAtTail(5);
        regs[CORE][NVC57D_GET / 4] = 0;
        consumeCorePuts = TRUE;
        SetRing(WINDOW, 30 * 4, 16);
        loseAfter = 3;
        return CheckLoss(&update) && publishedPut[CORE] == 8 &&
               publishedPut[WINDOW] == 0 && publishedPut[IMM] == 0;
    }
    if (!strcmp(test, "C1-protected-prefix-loss")) {
        /* The stock tail PUT includes the transition workaround and UPDATE. */
        channels[WINDOW].pb.buffer += 23;
        rings[WINDOW][0] = (22U << 18) | 0x80;
        update.subdev[0].flipTransitionWAR = channels[WINDOW].channelMask;
        loseAfter = 2;
        return CheckLoss(&update) && publishedPut[CORE] == 24 &&
               publishedPut[WINDOW] == 31 * 4 && publishedPut[IMM] == 0;
    }
    if (!strncmp(test, "C1-wrap-", 8)) {
        unsigned int stalled = WINDOW;

        if (!strcmp(test, "C1-wrap-imm")) {
            stalled = IMM;
        } else if (!strcmp(test, "C1-wrap-flip-lock")) {
            FlipLock(&update, 2);
            stalled = CORE;
        } else if (!strcmp(test, "C1-wrap-flip-lock-window")) {
            FlipLock(&update, 2);
        } else if (!strcmp(test, "C1-wrap-flip-lock-imm")) {
            FlipLock(&update, 2);
            stalled = IMM;
        } else if (!strcmp(test, "C1-wrap-after-update")) {
            update.subdev[0].flipTransitionWAR = channels[WINDOW].channelMask;
        }
        const NvU32 initialPut = !strcmp(test, "C1-wrap-after-update") ?
                                 23 * 4 : 30 * 4;
        SetRing(stalled, initialPut, 16);
        loseAfter = 2;
        return CheckLoss(&update) && publishedPut[stalled] == 0;
    }
    if (!strcmp(test, "C1")) {
        StartAtTail(5);
        regs[WINDOW][NVC57D_GET / 4] = NV_U32_MAX;
        loseAfter = 2;
        return CheckLoss(&update) && publishedPut[CORE] == 8 &&
               publishedPut[WINDOW] == 0 && publishedPut[IMM] == 0;
    }
    if (!strcmp(test, "C3")) {
        nvDmaDiscardEvo(&channels[CORE]);
        notifier = 1;
        if (!nvEvoWaitForCoreNotifier(&display, 0, 0, 0, 1)) {
            return FALSE;
        }
        notifier = NV_U32_MAX;
        loseAfter = 1;
        if (nvEvoWaitForCoreNotifier(&display, 0, 0, 0, 1) ||
            yields != loseAfter || !device.gpuLost) {
            return FALSE;
        }
        return !nvEvoIsCoreNotifierComplete(&display, 0, 0, 0, 1);
    }
    if (!strcmp(test, "C3-crc-transient")) {
        notifier = NV_U32_MAX;
        recoverAfter = 1;
        return nvEvoWaitForCRC32Notifier(&device, &notifier, 0, 0, 0, 1) &&
               yields == recoverAfter && !device.gpuLost;
    }
    if (!strcmp(test, "O3")) {
        for (unsigned int i = 0; i < CHANNELS; i++) {
            Reset();
            failKickoff = &channels[i];
            if (nvEvoUpdateC3(&device, &update, TRUE) || device.gpuLost) {
                return FALSE;
            }
        }

        Reset();
        device.numHeads = 2;
        for (unsigned int head = 0; head < 2; head++) {
            device.gpus[0].headControl[head].flipLock = TRUE;
            device.gpus[0].headControl[head].flipLockPin = NV_EVO_LOCK_PIN_INTERNAL_0;
        }
        update.subdev[0].flipLockQualifyingMask = channels[WINDOW].channelMask;
        failKickoff = &channels[WINDOW];
        return !nvEvoUpdateC3(&device, &update, TRUE) && !device.gpuLost;
    }
    assert(!strcmp(test, "transient"));
    regs[WINDOW][NVC57D_GET / 4] = NV_U32_MAX;
    recoverAfter = 2;
    return nvEvoUpdateC3(&device, &update, TRUE) && !device.gpuLost &&
           yields == recoverAfter &&
           channels[WINDOW].pb.put_offset != 0;
}
#endif

int main(int argc, char **argv)
{
    assert(argc == 2);
    Reset();
    if (!strncmp(argv[1], "poll-", 5)) {
        return CheckPoll(argv[1]) ? 0 : 1;
    }
    if (strncmp(argv[1], "C1", 2) && strncmp(argv[1], "C3", 2) &&
        strcmp(argv[1], "O3") && strcmp(argv[1], "transient")) {
        Healthy(argv[1]);
        return 0;
    }
#ifndef STOCK
    if (Check(argv[1])) {
        printf("PASS %s\n", argv[1]);
        return 0;
    }
    printf("FAIL %s\n", argv[1]);
#endif
    return 1;
}
