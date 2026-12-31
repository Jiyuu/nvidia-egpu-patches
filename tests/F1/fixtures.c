#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nvkms-dma.h"
#include "nvkms.h"
#include "nvkms-api.h"
#include "nvkms-lut.h"
#include "nvos.h"
#include "nv-modeset-interface.h"
#include "ctrl/ctrl0000/ctrl0000gpu.h"

#define NV_VERSION_STRING "620.85.02"

static NVDevEvoRec device;
static NVDispEvoRec display;
static NVSurfaceEvoRec surface;
static NVRgInterruptCallbackRec callback;
static unsigned int dpPre, dpPost;
static unsigned int hwCalls, surfaceReleases, callbackReleases, rmFrees;
static NvU32 liveRmHandle;

struct NvKmsPerOpenDev {
    NVDevEvoPtr pDevEvo;
    NVEvoApiHandlesRec surfaceHandles;
    NVEvoApiHandlesRec vblankIntrCallbackHandles[NVKMS_MAX_HEADS_PER_DISP];
};

enum { NvKmsPerOpenTypeIoctl };
struct NvKmsPerOpen {
    unsigned int type;
    enum NvKmsClientType clientType;
    struct { NVEvoApiHandlesRec devHandles; } ioctl;
};

static struct NvKmsPerOpenDev openDev = { .pDevEvo = &device };
static struct NvKmsPerOpen open = { .clientType = NVKMS_CLIENT_KERNEL_SPACE };
static void *surfaceHandle, *callbackHandle;

void *nvEvoGetPointerFromApiHandle(const NVEvoApiHandlesRec *handles, NvU32 handle)
{
    if (handle != 1) {
        return NULL;
    }
    if (handles == &open.ioctl.devHandles) {
        return &openDev;
    }
    if (handles == &openDev.surfaceHandles) {
        return surfaceHandle;
    }
    assert(handles == &openDev.vblankIntrCallbackHandles[0]);
    return callbackHandle;
}

void nvEvoDestroyApiHandle(NVEvoApiHandlesPtr handles, NvU32 handle)
{
    assert(handle == 1);
    if (handles == &openDev.surfaceHandles) {
        surfaceHandle = NULL;
    } else {
        assert(handles == &openDev.vblankIntrCallbackHandles[0]);
        callbackHandle = NULL;
    }
}

NVEvoApiHandlesRec *nvGetSurfaceHandlesFromOpenDev(struct NvKmsPerOpenDev *dev)
{
    return &dev->surfaceHandles;
}

struct ClearSurfaceUsageCache { int unused; };

static NvBool nvEvoIsSurfaceOwner(const NVSurfaceEvoRec *s,
                                  const struct NvKmsPerOpenDev *dev, NvU32 handle)
{
    return s == &surface && dev == &openDev && handle == 1;
}

static void ClearSurfaceUsageCollect(NVDevEvoPtr dev, NVSurfaceEvoPtr s,
                                     struct ClearSurfaceUsageCache *cache)
{
    hwCalls++;
}

static void ClearSurfaceUsageApply(NVDevEvoPtr dev,
                                   struct ClearSurfaceUsageCache *cache,
                                   NvBool skipUpdate)
{
    hwCalls++;
}

static void nvEvoDecrementSurfaceRefCntsWithSync(NVDevEvoPtr dev,
                                                NVSurfaceEvoPtr s, NvBool skip)
{
    surfaceReleases++;
}

static void nvApiHeadUnregisterRgInterruptCallback(NVDispEvoPtr disp,
                                                   NVRgInterruptCallbackRec *cb)
{
    callbackReleases++;
}

#include "cleanup.inc"

static NvBool Cleanup(void)
{
    struct NvKmsUnregisterSurfaceParams s = { .request = {
        .deviceHandle = 1, .surfaceHandle = 1,
    } };
    struct NvKmsUnregisterVblankIntrCallbackParams v = { .request = {
        .deviceHandle = 1, .callbackHandle = 1,
    } };

    surface.rmRefCnt = 2;
    surfaceHandle = &surface;
    callbackHandle = &callback;
    return UnregisterSurface(&open, &s) && UnregisterVblankIntrCallback(&open, &v) &&
           !surfaceHandle && !callbackHandle && surfaceReleases == 1 &&
           callbackReleases == 1 && hwCalls == 0;
}

NvBool nvEvoUpdateAndKickOff(const NVDispEvoRec *disp, NvBool sync,
                             NVEvoUpdateState *state, NvBool releaseElv)
{
    return FALSE;
}

static NvBool Update(NVDevEvoPtr dev, const NVEvoUpdateState *state, NvBool releaseElv)
{
    return FALSE;
}

NvBool nvEvoLUTNotifiersNeedCommit(NVDispEvoPtr disp)
{
    return FALSE;
}

int nvEvoCommitLUTNotifiers(NVDispEvoPtr disp)
{
    return -1;
}

static NvBool EvoUpdateAndKickOffWithNotifier(const NVDispEvoRec *disp, NvBool notify,
                                              NvBool sync, int notifier,
                                              NVEvoUpdateState *state, NvBool releaseElv)
{
    return FALSE;
}

#include "submissions.inc"

void *nvkms_memset(void *p, NvU8 value, size_t size)
{
    return memset(p, value, size);
}

void nvEvoPreModesetRegisterFlipOccurredEvent(NVDispEvoPtr disp, NvU32 head,
                                              const NVEvoModesetUpdateState *state) {}
void nvEvoPostModesetUnregisterFlipOccurredEvent(NVDispEvoPtr disp, NvU32 head,
                                                 const NVEvoModesetUpdateState *state) {}
void nvDPPreSetMode(NVDPLibConnectorPtr dp, const NVEvoModesetUpdateState *state) {}
void nvDPPostSetMode(NVDPLibConnectorPtr dp, const NVEvoModesetUpdateState *state) {}
void nvDPSerializerPreSetMode(NVDispEvoPtr disp, NVConnectorEvoPtr connector) { dpPre++; }
void nvDPSerializerPostSetMode(NVDispEvoPtr disp, NVConnectorEvoPtr connector) { dpPost++; }
static void SetLinkHandOffOnDpDdcPartners(NVConnectorEvoPtr connector,
                                          NVDispEvoPtr disp, NvBool enable) {}

#include "modeset.inc"

static NvBool Modeset(void)
{
    NVConnectorEvoRec connector = { .type = NVKMS_CONNECTOR_TYPE_DP_SERIALIZER };
    NVEvoModesetUpdateState state = { };
    NvBool submitted = TRUE;

    connector.displayId = nvNvU32ToDpyId(1);
    state.connectorIds = nvAddDpyIdToEmptyDpyIdList(connector.displayId);
    nvListInit(&display.connectorList);
    nvListAppend(&connector.connectorListEntry, &display.connectorList);

#ifdef REPORTS_MODESET_STATUS
    submitted = KickoffModesetUpdateState(&display, &state);
#else
    KickoffModesetUpdateState(&display, &state);
#endif
    nvListDel(&connector.connectorListEntry);
    return !submitted && dpPre == 1 && dpPost == 0;
}

static NvBool Submissions(void)
{
    static const struct _nv_evo_hal hal = { .Update = Update };
    NVEvoUpdateState state = { };

    device.hal = &hal;
#ifdef REPORTS_SUBMISSION_STATUS
    return !nvDoIMPUpdateEvo(&display, &state) && !nvEvoFlipUpdate(&display, &state);
#else
    nvDoIMPUpdateEvo(&display, &state);
    nvEvoFlipUpdate(&display, &state);
    return FALSE;
#endif
}

NvBool nvEvoIsGpuLost(NVDevEvoPtr dev) { return dev->gpuLost; }
static void VrrUnstallNow(NVDispEvoPtr disp) { hwCalls++; }
static NvU32 UpdateLUTTimer(NVDispEvoPtr disp, NvU32 head, NvBool base, NvBool output)
{
    hwCalls++;
    return 10;
}
static void ScheduleLutUpdate(NVDispEvoPtr disp, NvU32 head, NvU32 data, NvU64 usec)
{
    hwCalls++;
}

static NVConnectorEvoPtr nvGetConnectorFromDisp(NVDispEvoPtr disp, NVDpyId id)
{
    static NVConnectorEvoRec connector = { .type = NVKMS_CONNECTOR_TYPE_DP_SERIALIZER };
    return &connector;
}

static void nvDPNotifyShortPulse(NVDPLibConnectorPtr connector) { hwCalls++; }
void nvDPSerializerHandleDPIRQ(NVDispEvoPtr disp, NVConnectorEvoPtr connector)
{
    hwCalls++;
}

#include "timers.inc"

static NvBool Timers(void)
{
    hwCalls = 0;
    VrrUnstallTimer(&display, 0);
    UpdateLUTTimerNVKMS(&display, 0);
    nvHandleDPIRQEventDeferredWork(&display, 0);
    return hwCalls == 0;
}

NVEvoGlobal nvEvoGlobal;
static void nvFreeNvPushDevice(NVDevEvoPtr dev) {}
static void FreeGpuVASpace(NVDevEvoPtr dev) {}
static void UnregisterNonStallInterruptCallback(NVDevEvoPtr dev) {}
static void FreeSubDevice(NVDevEvoPtr dev, NVSubDeviceEvoPtr sub) {}
static void CloseDevice(NVDevEvoPtr dev) {}
void nvRmCloseDeviceEvo(NVDevEvoPtr dev) {}
static void nvDPFreeTimer(NVDPLibTimerPtr timer) {}

NvU32 nvRmApiFree(NvU32 client, NvU32 parent, NvU32 object)
{
    assert(object == liveRmHandle);
    rmFrees++;
    return 0;
}

void *nvUnixRmHandleReallocMem(void *p, NvLength size) { return realloc(p, size); }
void nvUnixRmHandleFreeMem(void *p) { free(p); }
void nvkms_free_timer(nvkms_timer_handle_t *timer) {}
void nvEvoCancelPostFlipIMPTimer(NVDevEvoPtr dev) {}
void nvCancelLowerDispBandwidthTimer(NVDevEvoPtr dev) {}
void nvCancelVrrFrameReleaseTimers(NVDevEvoPtr dev, NvU32 heads) {}

#include "rm-free.inc"

static unsigned int retiredCallbacks, detachedFrees;

void nvRmFreeLostRgLine1Callbacks(NVDevEvoPtr dev)
{
    retiredCallbacks++;
}

NvBool nvFreeDevEvo(NVDevEvoPtr dev)
{
    detachedFrees++;
    assert(dev == &device && dev->allocRefCnt == 1);
    nvListDel(&dev->devListEntry);
    return TRUE;
}

#include "detach.inc"

static NvBool Detach(NvBool notified, NvBool retained)
{
#ifdef HAS_GPU_DETACH_NOTIFICATION
    static NVDevEvoRec other;

    nvListInit(&nvEvoGlobal.devList);
    nvListAppend(&device.devListEntry, &nvEvoGlobal.devList);
    nvListAppend(&other.devListEntry, &nvEvoGlobal.devList);
    retiredCallbacks = detachedFrees = 0;
    device.gpuLost = notified;
    device.lostGpuId = notified ? 1 : 0;
    for (unsigned int i = 0; i < ARRAY_LEN(device.openedGpuIds); i++) {
        device.openedGpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
        other.openedGpuIds[i] = NV0000_CTRL_GPU_INVALID_ID;
    }
    /* A late confirmation must also match a non-first opened GPU ID. */
    if (!notified) {
        device.openedGpuIds[ARRAY_LEN(device.openedGpuIds) - 1] = 1;
    }
    device.allocRefCnt = retained ? 0 : 1;
    device.rmDetached = FALSE;
    other.gpuLost = FALSE;
    other.rmDetached = FALSE;
    other.lostGpuId = 2;
    other.openedGpuIds[0] = 2;
    nvKmsGpuDetached(1);
    return retiredCallbacks == 1 && detachedFrees == (retained ? 1 : 0) &&
           device.rmDetached && device.gpuLost && device.lostGpuId == 1 &&
           !other.rmDetached && !other.gpuLost;
#else
    return FALSE;
#endif
}

static unsigned int idleAllocations, idlePolls, accelWrites;
static NvBool failIdleUpdate;
static NvU32 accelerators;
static void *idleAllocation;

void *nvInternalAlloc(size_t size, NvBool zero)
{
    assert(zero);
    idleAllocations++;
    idleAllocation = calloc(1, size);
    return idleAllocation;
}

void nvInternalFree(void *p)
{
    if (idleAllocations && p == idleAllocation) {
        idleAllocations--;
        free(p);
        idleAllocation = NULL;
    }
}

static NvU32 GetAccelerators(NVDevEvoPtr dev, NVEvoChannelPtr channel, NvU32 sd)
{
    return accelerators;
}

static NvBool SetAccelerators(NVDevEvoPtr dev, NVEvoChannelPtr channel, NvU32 sd,
                              NvU32 value, NvU32 mask)
{
    accelWrites++;
    accelerators = value;
    return TRUE;
}

static void ForceFlipToNull(NVDevEvoPtr dev, NVEvoChannelPtr channel,
                            NVEvoUpdateState *update, const NVFlipChannelEvoHwState *state)
{
    update->subdev[0].channelMask |= channel->channelMask;
}

NvBool nvEvoUpdateC3(NVDevEvoPtr dev, const NVEvoUpdateState *update, NvBool releaseElv)
{
    assert(update->subdev[0].channelMask == dev->window[0]->channelMask);
    return !failIdleUpdate;
}

static NvBool PollForChannelIdle(NVDevEvoPtr dev, NVEvoChannelPtr channel)
{
    idlePolls++;
    return TRUE;
}

#include "idle.inc"

static NvBool Idle(NvBool fail)
{
    NVEvoChannel window = {
        .channelMask = DRF_IDX_DEF64(_EVO, _CHANNEL_MASK, _WINDOW, 0, _ENABLE),
    };
    const NVEvoIdleChannelState state = { .channelMask = window.channelMask };
    static NVDevEvoRec dev;
    NvBool result;

    dev.window[0] = &window;
    dev.numWindows = 1;
    accelerators = 8;
    accelWrites = idlePolls = 0;
    failIdleUpdate = fail;
    if (!fail) {
        assert(StockForceIdle(&dev, &state, 3));
        assert(idleAllocations == 0 && accelWrites == 2 &&
               idlePolls == 1 && accelerators == 8);
        accelWrites = idlePolls = 0;
    }
    result = EvoForceIdleSatelliteChannelsWithAccel(&dev, &state, 3);
    return result == !fail && idleAllocations == 0 && accelWrites == 2 &&
           idlePolls == (fail ? 0 : 1) && accelerators == 8;
}

static NvBool FreeReusedHandle(void)
{
    static NVDevEvoRec replacement;
    NvBool lateFreeWasSkipped;

    nvEvoGlobal.clientHandle = 1;
    assert(nvInitUnixRmHandleAllocator(&device.handleAllocator, 1, 1));
    assert(nvInitUnixRmHandleAllocator(&replacement.handleAllocator, 1, 1));
    device.deviceHandle = nvGenerateUnixRmHandle(&device.handleAllocator);
    replacement.deviceHandle = nvGenerateUnixRmHandle(&replacement.handleAllocator);
    liveRmHandle = replacement.deviceHandle;
    assert(liveRmHandle != 0 && liveRmHandle == device.deviceHandle);

    nvRmFreeDeviceEvo(&device);
    lateFreeWasSkipped = device.deviceHandle == 0 && rmFrees == 0;

    nvRmFreeDeviceEvo(&replacement);
    return lateFreeWasSkipped && replacement.deviceHandle == 0 && rmFrees == 1;
}

int nvkms_strcmp(const char *a, const char *b) { return strcmp(a, b); }

#include "rm-handshake.inc"
#include "kapi-handshake.inc"

static NvBool Abi(void)
{
    nvidia_modeset_rm_ops_t rm = { .version_string = NV_VERSION_STRING };
    struct NvKmsKapiFunctionsTable kapi = { .versionString = NV_VERSION_STRING };

    return nvidia_get_rm_ops(&rm) != NV_OK &&
           !rm.system_info.allow_write_combining &&
           !OldKapiCaller(&kapi) && kapi.enumerateGpus == NULL;
}

static int Report(const char *claim, NvBool pass)
{
    printf("%s %s\n", pass ? "PASS" : "FAIL", claim);
    return !pass;
}

int main(void)
{
    int status = 0;

    device.gpuLost = TRUE;
    display.pDevEvo = &device;
    device.pDispEvo[0] = &display;
    status |= Report("A1 lost surface and callback unregister", Cleanup());
    status |= Report("C2 failed submission wrappers", Submissions());
    status |= Report("C2 skips DP work after failed modeset kickoff", Modeset());
    status |= Report("C6 lost VRR, LUT and DP callbacks", Timers());
    status |= Report("O1 stale RM handle free", FreeReusedHandle());
    status |= Report("O1 callback storage retired after RM detach", Detach(TRUE, TRUE));
    status |= Report("N3 live RM detach without prior loss notification", Detach(FALSE, FALSE));
    status |= Report("N3 retained RM detach without prior loss notification", Detach(FALSE, TRUE));
    status |= Report("N4 stock and patched healthy idle cleanup match", Idle(FALSE));
    status |= Report("N4 failed idle update restores accelerators and frees state", Idle(TRUE));
    status |= Report("C5 reject old ABI before table writes", Abi());
    return status;
}
