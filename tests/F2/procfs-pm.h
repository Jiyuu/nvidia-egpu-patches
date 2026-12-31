#include <setjmp.h>

typedef bool NvBool;
typedef uintptr_t NvUPtr;
typedef int NV_STATUS;

#define NV_TRUE true
#define NV_OK 0
#define NVOS_STATUS_SUCCESS 0
#define NVKMS_KAPI_SUPPORTED_EVENTS_MASK 7u
#define NVKMS_CLIENT_KERNEL_SPACE 1
#define PF_NOFREEZE 1
#define PF_KTHREAD 2
#define TIF_SIGPENDING 0
#define DECLARE_WAIT_QUEUE_HEAD(name) int name
#define NVKMS_KAPI_ALLOCATION_TYPE_SCANOUT 1
#define NvKmsSurfaceMemoryLayoutBlockLinear 1

struct NvKmsKapiAllocateMemoryParams {
    int layout, type;
    NvU64 size;
    bool useVideoMemory, noDisplayCaching;
    bool *compressible;
};

enum {
    NVKMS_IOCTL_DECLARE_EVENT_INTEREST = 1,
    NVKMS_IOCTL_UNREGISTER_SURFACE,
    NVKMS_IOCTL_UNREGISTER_VBLANK_INTR_CALLBACK,
    NVKMS_IOCTL_FREE_DEVICE,
    NVKMS_IOCTL_GET_NEXT_EVENT,
};

struct NvKmsDeclareEventInterestParams { struct { NvU32 interestMask; } request; };
struct NvKmsUnregisterSurfaceParams {
    struct { NvU32 deviceHandle, surfaceHandle; bool skipSync; } request;
};
struct NvKmsUnregisterVblankIntrCallbackParams {
    struct { NvU32 deviceHandle, dispHandle, head, callbackHandle; } request;
};
struct NvKmsFreeDeviceParams { struct { NvU32 deviceHandle; } request; };
struct NvKmsKapiSurface { NvU32 hKmsHandle; };
struct NvKmsKapiVblankIntrCallback { NvU32 hKmsHandle; };

typedef struct nv_kthread_q_item {
    void (*run)(void *);
    void *arg;
} nv_kthread_q_item_t;

struct nvkms_per_open {
    void *data;
    int type;
    NvU32 gpu_id;
    union {
        struct {
            struct {
                int lock;
                struct NvKmsKapiDevice *device;
                nv_kthread_q_item_t nv_kthread_q_item;
            } events;
        } kernel;
    } u;
    nv_kthread_q_item_t deferred_close_q_item;
};

static int nvkms_lock, nvkms_kthread_q;
static bool procfs_test, pm_writer, device_mutex, pm_lost;
static bool pm_rwsem_waiters;
static enum {
    PM_NO_RACE, PM_RWSEM_RACE, PM_NORMAL_WAKE, PM_LATE_LOSS,
    PM_IOCTL_LOSS, PM_IOCTL_HEALTHY,
} pm_race;
static bool pm_freezing, pm_notify_freezer;
static bool pm_wake_sent;
static unsigned int pm_timeouts, pm_allocs, pm_handles_freed;
static unsigned int pm_reads, pm_readers, pm_suspends, pm_resumes;
static unsigned int pm_ioctls[6], pm_closes, pm_opens_freed, pm_flushes, pm_events;
static jmp_buf pm_blocked;
static const char *pm_wait_site;
static nv_kthread_q_item_t *queued_item;
static struct { unsigned int flags; } pm_task __attribute__((unused)) = { PF_NOFREEZE };

static void pm_wait(const char *site)
{
    assert(device_mutex && pm_writer);
    pm_wait_site = site;
    longjmp(pm_blocked, 1);
}

static void pm_no_wake(const char *site)
{
    pm_wait_site = site;
    longjmp(pm_blocked, 1);
}

static int nvkms_read_trylock_pm_lock(void)
{
    if (pm_writer || pm_rwsem_waiters)
        return 1;
    pm_reads++;
    pm_readers++;
    return 0;
}

static void nvkms_read_lock_pm_lock(void)
{
    if (pm_race == PM_RWSEM_RACE) {
        /* The stock down_read waits on the rwsem's own queue. */
        assert(pm_writer);
        pm_writer = false;
        pm_rwsem_waiters = true;
        assert(nvkms_read_trylock_pm_lock());
        pm_rwsem_waiters = false;
    } else if (pm_race == PM_NORMAL_WAKE || pm_race == PM_IOCTL_HEALTHY) {
        assert(pm_writer);
        /* Stock's freezable user finishes only after healthy resume and thaw. */
        pm_writer = false;
    }
    if (nvkms_read_trylock_pm_lock())
        pm_wait("PM read lock");
}

static void nvkms_read_unlock_pm_lock(void) { assert(pm_readers-- > 0); }
static void nvkms_write_lock_pm_lock(void)
{
    assert(!pm_writer && !pm_readers);
    pm_writer = true;
}

static void nvkms_write_unlock_pm_lock(void)
{
    assert(pm_writer && !device_mutex);
    pm_writer = false;
}

static void down(int *lock) { assert((*lock)++ == 0); }
static void up(int *lock) { assert(--*lock == 0); }
static bool nvkms_is_gpu_lost(NvU32 gpu_id) { return pm_lost && gpu_id == 42; }
static void nvKmsKapiSuspendResume(bool suspend) {}
static void nvKmsSuspend(NvU32 gpu_id) { pm_suspends++; }
static void nvKmsResume(NvU32 gpu_id) { pm_resumes++; }
static void nvKmsClose(void *data) { assert(data && nvkms_lock); pm_closes++; }
static void nvkms_free(void *ptr, size_t size) { pm_opens_freed++; }
static int nvkms_ioctl_common(struct nvkms_per_open *popen, NvU32 cmd,
                              NvU64 args, size_t size, bool interruptible)
{
    assert(popen->data && cmd > 0 && cmd <= NVKMS_IOCTL_GET_NEXT_EVENT);
    pm_ioctls[cmd]++;
    return 0;
}

static void nv_kthread_q_flush(int *q)
{
    if (pm_writer)
        pm_wait("shared NVKMS queue flush");
    pm_flushes++;
}

static void nv_kthread_q_item_init(nv_kthread_q_item_t *item, void (*fn)(void *), void *arg)
{
    item->run = fn;
    item->arg = arg;
}

static void nvkms_queue_work(int *q, nv_kthread_q_item_t *item)
{
    assert(!queued_item);
    queued_item = item;
}

static NvBool nvkms_ioctl_from_kapi(struct nvkms_per_open *popen, NvU32 cmd,
                                     void *args, size_t size);
static NvBool stocknvkms_ioctl_from_kapi(struct nvkms_per_open *popen, NvU32 cmd,
                                          void *args, size_t size);

static void nvKmsKapiHandleEventQueueChange(struct NvKmsKapiDevice *device)
{
    if (!device)
        return;
    assert(device->live);
    if ((stock_run ? stocknvkms_ioctl_from_kapi : nvkms_ioctl_from_kapi)(
            device->pKmsOpen, NVKMS_IOCTL_GET_NEXT_EVENT, NULL, 0))
        pm_events++;
}

static void pm_private_wake(void)
{
    if (pm_wake_sent)
        return;
    pm_wake_sent = true;
    if (pm_race == PM_RWSEM_RACE || pm_race == PM_NORMAL_WAKE) {
        assert(pm_writer);
        pm_writer = false;
        /* A blocking reader sets WAITERS before the KAPI worker retries. */
        pm_rwsem_waiters = pm_race == PM_RWSEM_RACE;
    } else if (pm_race == PM_NO_RACE) {
        pm_wait("KAPI PM wait");
    } else if (pm_race == PM_IOCTL_LOSS || pm_race == PM_IOCTL_HEALTHY) {
        assert((pm_task.flags & PF_NOFREEZE) && nv.readers && !drm_srcu_readers);
        /* The freezer skips this waiter; it remains asleep with PM held. */
        pm_freezing = true;
    }
}

static void pm_without_private_wake(void)
{
    if (pm_race == PM_RWSEM_RACE) {
        assert(pm_rwsem_waiters);
        /* The rwsem grants the ordinary reader and clears WAITERS itself. */
        pm_rwsem_waiters = false;
    } else if (pm_race == PM_IOCTL_HEALTHY) {
        assert(pm_freezing && pm_writer && (pm_task.flags & PF_NOFREEZE));
        /* Healthy device resume and thaw finish before procfs resume(0). */
        pm_freezing = false;
        pm_writer = false;
    } else {
        assert((pm_race == PM_LATE_LOSS || pm_race == PM_IOCTL_LOSS) && pm_writer);
        /* Loss on wake, while device resume still cannot finish the unbind. */
        pm_lost = true;
    }
}

#define msecs_to_jiffies(ms) (ms)
#define smp_mb() ((void)0)
static void current_restore_flags(unsigned int saved, unsigned int mask)
{
    pm_task.flags = (pm_task.flags & ~mask) | (saved & mask);
}
#define freezing(task) (pm_freezing && !((task)->flags & PF_NOFREEZE))
#define set_thread_flag(flag) (pm_notify_freezer = true)
#define current (&pm_task)
#undef wait_event
#define wait_event(wq, condition) do { \
    if (!(condition)) { \
        pm_private_wake(); \
        if (!(condition)) { \
            pm_without_private_wake(); \
            pm_no_wake("KAPI PM waiter has no further wakeup"); \
        } \
    } \
} while (0)
#define wait_event_timeout(wq, condition, timeout) ({ \
    assert((timeout) > 0 && (timeout) <= 100); \
    bool ready = (condition); \
    if (!ready) { \
        pm_private_wake(); \
        ready = (condition); \
        if (!ready) { \
            /* First expiration still sees contention: exercise the retry. */ \
            assert(pm_timeouts < 2); \
            if (++pm_timeouts == 2) pm_without_private_wake(); \
            ready = (condition); \
        } \
    } \
    ready; \
})
static void try_to_freeze(void)
{
    if (pm_race == PM_IOCTL_LOSS) {
        assert(nv.readers);
        pm_no_wake("ioctl froze with a DRM reader before loss on wake");
    }
    if (pm_race == PM_IOCTL_HEALTHY) {
        /* The baseline's frozen reader is harmless when no GPU unbinds. */
        assert(pm_writer);
        pm_writer = false;
        return;
    }
    pm_private_wake();
}
#define cond_resched() ((void)0)
#define nvKmsKapiLogDeviceDebug(...) ((void)0)
#define nvRmApiUnmapMemory(...) NV_OK
#define nvRmApiFree(...) NVOS_STATUS_SUCCESS
#define nvFreeUnixRmHandle(...) ((void)0)
#define nvKmsKapiFree(...) ((void)0)

static struct NvKmsKapiMemory *AllocMemoryObjectAndHandle(
    struct NvKmsKapiDevice *device, NvU32 *handle)
{
    static struct NvKmsKapiMemory memory;

    assert(device->live);
    *handle = 1;
    return &memory;
}

static bool nvKmsKapiAllocateVideoMemory(struct NvKmsKapiDevice *device, NvU32 handle,
                                        int layout, NvU64 size, int type, bool *compressible)
{
    assert(device->live && !pm_writer && pm_readers);
    pm_allocs++;
    return true;
}
#define nvKmsKapiAllocateSystemMemory nvKmsKapiAllocateVideoMemory
static void nvKmsKapiFreeRmHandle(struct NvKmsKapiDevice *device, NvU32 handle)
{
    assert(device->live);
    pm_handles_freed++;
}
static void FreeMemory(struct NvKmsKapiDevice *device, struct NvKmsKapiMemory *memory) {}
#include "procfs-functions.h"
#undef current
#undef wait_event
#define wait_event(wq, condition) do { \
    if (!(condition)) finish_ordinary_reader(); \
    assert(condition); \
} while (0)

static void pm_release_vblank(struct NvKmsKapiDevice *device)
{
    struct NvKmsKapiVblankIntrCallback callback = { .hKmsHandle = 1 };

    UnregisterVblankIntrCallback(device, 0, &callback);
}

static void pm_release_surface(struct NvKmsKapiDevice *device)
{
    struct NvKmsKapiSurface surface = { .hKmsHandle = 1 };

    if (stock_run)
        stockDestroySurface(device, &surface);
    else
        DestroySurface(device, &surface);
}
