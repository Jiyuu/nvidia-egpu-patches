#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NV_DRM_FBDEV_AVAILABLE
#define NV_VMF_INSERT_PFN_PRESENT
#define NV_API_CALL
#define NV_DRM_DEV_LOG_INFO(...) ((void)0)
#define NV_DRM_DEV_LOG_ERR(...) ((void)0)
#define NV_DRM_DEV_DEBUG_DRIVER(...) ((void)0)
#define WARN_ON(expr) assert(!(expr))
#define BUG_ON(expr) assert(!(expr))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, value) ((x) = (value))
#define spin_lock_irqsave(lock, flags) ((flags) = 0)
#define spin_unlock_irqrestore(lock, flags) ((void)(flags))
#define wake_up_all(wq) ((void)0)
#define wait_event(wq, condition) do { \
    if (!(condition)) finish_ordinary_reader(); \
    assert(condition); \
} while (0)
#define container_of(ptr, type, member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define list_first_entry(head, type, member) container_of((head)->next, type, member)
#define VM_FAULT_SIGBUS 2
#define VM_FAULT_NOPAGE 4
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL << PAGE_SHIFT)
#define ERR_PTR(error) ((void *)(intptr_t)(error))
#define NV_MIN(a, b) ((a) < (b) ? (a) : (b))
#define NV_FALSE false
#define DRIVER_MODESET 1
#define NVKMS_KAPI_REG_WAITER_SUCCESS 0
#define DRM_IOCTL_MODE_REVOKE_LEASE 1

typedef unsigned int NvU32;
typedef uint64_t NvU64;
typedef int NvKmsKapiRegisterWaiterResult;
typedef unsigned int vm_fault_t;

struct page { int unused; };
struct nvkms_per_open;
struct NvKmsKapiNisoSurface {
    NvU32 hKmsHandle, hRmHandle;
    bool mapped;
    void *pLinearAddress;
};
struct NvKmsKapiDevice {
    int live;
    struct nvkms_per_open *pKmsOpen;
    NvU32 hKmsDevice, hKmsDisp, hRmClient, hRmDevice, hRmSubDevice;
    NvU32 gpuId;
    void *eventCallback;
    int handleAllocator;
    struct NvKmsKapiNisoSurface semaphore, notifier;
};
struct NvKmsKapiMemory {
    NvU32 hRmHandle;
    NvU64 size;
    struct { int layout; struct { bool genericMemory; } blockLinear; } surfaceParams;
    bool noDisplayCaching, isVidmem, isContiguous;
};
struct NvKmsKapiSemaphoreSurfaceCallback;
struct list_head { struct list_head *next, *prev; };
struct dma_fence_cb { int unused; };
struct dma_fence { struct dma_fence_cb *callback; unsigned int refs; };
struct nv_drm_device;
struct inode { void *i_mapping; };
struct drm_device {
    struct nv_drm_device *private;
    bool unplugged;
    struct inode *anon_inode;
    unsigned int refs;
};
struct drm_minor { struct drm_device *dev; };
struct drm_file { struct drm_minor *minor; };
struct file { struct drm_file *private_data; };
struct nv_drm_device {
    struct { NvU32 gpu_id; } gpu_info;
    struct drm_device *dev;
    struct NvKmsKapiDevice *pDevice;
    void *shutdown_task;
    bool readers_stopped, gpu_lost, hasFramebufferConsole, subOwnershipGranted;
    unsigned int readers, ordinary_readers;
    bool ordinary_readers_stopped;
    int enable_event_handling;
    int lock, hotplug_event_work, content_protection_event_work;
    int fence_contexts, kapi_surfaces, kapi_memory;
    int flip_event_wq;
    int vblank_worker;
};
struct nv_drm_plane_fence_cb_data {
    struct dma_fence_cb dma_fence_cb;
    struct list_head entry;
    struct nv_drm_device *nv_dev;
    NvU32 semaphore_index;
};
struct nv_drm_kapi_resource { int unused; };
struct nv_drm_fence_context {
    struct nv_drm_device *nv_dev;
    int fenceSemIndex;
    struct nv_drm_kapi_resource kapi;
};
struct nv_drm_semsurf_fence_ctx {
    struct nv_drm_fence_context base;
    void *pSemSurface;
    int worker, lock;
    struct list_head pending_waits;
    struct { int kernel_timer; } timer;
    struct {
        struct { NvU64 wait_value; } *local;
        struct NvKmsKapiSemaphoreSurfaceCallback *nvKms;
    } callback;
};
struct nv_drm_sync_fd_wait_data {
    struct nv_drm_semsurf_fence_ctx *ctx;
    struct list_head pending_node;
    struct dma_fence *fence;
    struct dma_fence_cb dma_fence_cb;
    NvU64 pre_wait_value, post_wait_value;
};
struct drm_gem_object { int unused; };
struct nv_drm_gem_object { struct nv_drm_device *nv_dev; void *pMemory; int kapi; };
struct nv_drm_gem_nvkms_memory {
    struct nv_drm_gem_object base;
    struct page **pages;
    unsigned long pages_count;
    bool physically_mapped, was_mmapped;
    int map_lock;
    void *pPhysicalAddress, *pWriteCombinedIORemapAddress;
};
struct vm_area_struct { void *vm_private_data; };
struct vm_fault { unsigned long address; };
struct sg_table { int unused; };
static unsigned int plane_signals, semsurf_signals, shutdowns, releases;
static unsigned int pfn_inserts, revocations, sg_builds, page_queries;
static unsigned int semsurf_releases, forced_completions, core_removals;
static bool in_irq, retired_before_revoke;
static bool stock_run, shutdown_admitted, shutdown_irq_admitted;
static bool check_lifetime;
static bool client_fb_active;
static unsigned int client_commits, client_warnings;
static unsigned int gets, final_puts;
static unsigned int drm_srcu_readers;
static bool ordinary_active, completion_active, drained_before_core;
static int ordinary_idx, completion_idx;
static vm_fault_t fault_at_core_removal;
static void *current;
static struct sg_table sg;
static struct page ram;
static NvU64 page_array[1];
static struct NvKmsKapiDevice kapi = { .live = 1 };
static struct inode inode;
static struct drm_device drm = { .private = NULL, .anon_inode = &inode };
static struct nv_drm_device nv = { .dev = &drm, .pDevice = &kapi };
static struct nv_drm_device *listed;

static struct nv_drm_device *to_nv_device(struct drm_device *dev) { return dev->private; }
static bool in_interrupt(void) { return in_irq; }
static bool drm_dev_enter(struct drm_device *dev, int *idx)
{
    *idx = 0;
    if (dev->unplugged)
        return false;
    drm_srcu_readers++;
    return true;
}
static void drm_dev_exit(int idx) { assert(drm_srcu_readers-- > 0); }
static bool nv_drm_ioctl_needs_device(unsigned int cmd) { return true; }
static long drm_ioctl(struct file *file, unsigned int cmd, unsigned long arg);
static long drm_compat_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    return drm_ioctl(file, cmd, arg);
}
static void nv_drm_get_revoked_objects(struct drm_device *dev, struct drm_file *file,
                                       unsigned int cmd, unsigned long arg,
                                       int **objects, int *count) {}
static void nv_drm_finish_revoking_objects(struct drm_device *dev, struct drm_file *file,
                                           int *objects, int count) {}
static bool drm_core_check_feature(struct drm_device *dev, int feature) { return true; }
static bool list_empty(struct list_head *head) { return head->next == head; }
static void list_del_init(struct list_head *entry)
{
    entry->prev->next = entry->next;
    entry->next->prev = entry->prev;
    entry->next = entry->prev = entry;
}
static void dma_fence_put(struct dma_fence *fence)
{
    assert(fence->refs > 0);
    fence->refs--;
}
static void dma_fence_remove_callback(struct dma_fence *fence, struct dma_fence_cb *cb)
{
    struct nv_drm_sync_fd_wait_data *wait =
        container_of(cb, struct nv_drm_sync_fd_wait_data, dma_fence_cb);

    assert(fence->callback == cb && wait->ctx->worker && wait->ctx->timer.kernel_timer);
    fence->callback = NULL;
}
static void nv_drm_free(void *ptr) {}
static void __nv_drm_semsurf_free_wait_data(struct nv_drm_sync_fd_wait_data *wait) {}
static void mutex_lock(int *lock) {}
static void mutex_unlock(int *lock) {}
static void mutex_init(int *lock) {}
static void atomic_set(int *value, bool enabled) { *value = enabled; }
static void cancel_delayed_work_sync(int *work) {}
static void drm_kms_helper_poll_fini(struct drm_device *dev) {}
static void nv_drm_drain_plane_fences(struct nv_drm_device *dev) {}
static void nv_drm_drain_vblank(struct nv_drm_device *dev);
static void drm_modeset_lock_all(struct drm_device *dev) {}
static void drm_modeset_unlock_all(struct drm_device *dev) {}
static void nv_drm_cancel_flips(struct nv_drm_device *dev) {}
static void nv_drm_release_scanout(struct nv_drm_device *dev) {}
static void nv_drm_release_scanout_fbs(struct drm_device *dev)
{
    if (dev->private->gpu_lost)
        assert(dev->private->readers_stopped);
    client_fb_active = false;
}
static void nv_free_drm_lut_surface_pool(struct nv_drm_device *dev);
static bool nv_drm_vblank_module_param;
static void drm_mode_config_cleanup(struct drm_device *dev) {}
static void drm_dev_get(struct drm_device *dev)
{
    assert(dev->refs > 0);
    dev->refs++;
    gets++;
}
static void drm_dev_put(struct drm_device *dev)
{
    if (!check_lifetime)
        return;
    assert(dev->refs > 0);
    if (--dev->refs == 0) {
        assert(revocations == 1 && !kapi.live);
        dev->private = NULL;
        final_puts++;
    }
}
static void drm_dev_unregister(struct drm_device *dev);
static void drm_dev_unplug(struct drm_device *dev);
static void drm_client_dev_unregister(struct drm_device *dev);
static void finish_ordinary_reader(void);
static struct nv_drm_device *nv_drm_pop_device(void)
{
    struct nv_drm_device *dev = listed;

    listed = NULL;
    return dev;
}
static struct nv_drm_device *nv_drm_find_and_remove_device(NvU32 gpu)
{
    return nv_drm_pop_device();
}
static void iounmap(void *address) {}
static void unmap_mapping_range(void *map, int offset, int length, int even_cows)
{
    assert(nv.readers_stopped && nv.readers == 0 && even_cows);
    revocations++;
}
static void nv_drm_release_kapi_resources(struct nv_drm_device *dev, int *list)
{
    if (list == &dev->kapi_memory)
        retired_before_revoke = revocations == 0;
}
static struct nv_drm_semsurf_fence_ctx *to_semsurf_fence_ctx(struct nv_drm_fence_context *base)
{
    return container_of(base, struct nv_drm_semsurf_fence_ctx, base);
}
static void nv_drm_workthread_shutdown(int *worker) { *worker = 1; }

#include "procfs-pm.h"

static void nv_drm_drain_vblank(struct nv_drm_device *dev)
{
    if (procfs_test)
        pm_release_vblank(dev->pDevice);
}

static void nv_free_drm_lut_surface_pool(struct nv_drm_device *dev)
{
    if (procfs_test)
        pm_release_surface(dev->pDevice);
}

static void nv_timer_delete_sync(int *timer) { *timer = 1; }
static void __nv_drm_semsurf_force_complete_pending(struct nv_drm_semsurf_fence_ctx *ctx)
{
    assert(ctx->worker && ctx->timer.kernel_timer);
    forced_completions++;
}
static struct nv_drm_gem_nvkms_memory *to_nv_nvkms_memory(struct nv_drm_gem_object *gem)
{
    return container_of(gem, struct nv_drm_gem_nvkms_memory, base);
}
static unsigned long nv_drm_vma_fault_get_page_offset(struct vm_fault *f,
                                                       struct drm_gem_object *gem)
{
    return 0;
}
static unsigned long page_to_pfn(struct page *page) { return 5; }
static vm_fault_t vmf_insert_pfn(struct vm_area_struct *vma, unsigned long addr,
                                unsigned long pfn)
{
    pfn_inserts++;
    return VM_FAULT_NOPAGE;
}
static struct sg_table *nv_drm_prime_pages_to_sg(struct drm_device *dev,
                                                struct page **pages,
                                                unsigned long count)
{
    sg_builds++;
    return &sg;
}

static void drm_atomic_helper_shutdown(struct drm_device *dev);
static void complete_pending(void);
static void release_ownership(struct NvKmsKapiDevice *device)
{
    assert(device->live);
    releases++;
    complete_pending();
}
static void signal_display(struct NvKmsKapiDevice *device, NvU32 semaphore)
{
    assert(device->live);
    plane_signals++;
}
static int register_semsurf(struct NvKmsKapiDevice *device, void *semaphore,
                            void *callback, void *data, int idx,
                            NvU64 before, NvU64 after, void *handle)
{
    assert(device->live);
    semsurf_signals++;
    return NVKMS_KAPI_REG_WAITER_SUCCESS;
}
static bool declare_events(struct NvKmsKapiDevice *device, int events)
{
    if (procfs_test)
        return stock_run ? stockDeclareEventInterest(device, events) :
                           DeclareEventInterest(device, events);
    return device->live && !events;
}
static void unregister_semsurf(struct NvKmsKapiDevice *device, void *surface,
                              int idx, NvU64 value,
                              struct NvKmsKapiSemaphoreSurfaceCallback *callback) {}
static void free_semsurf(struct NvKmsKapiDevice *device, void *surface)
{
    assert(device->live);
    semsurf_releases++;
}
static bool is_device_lost(NvU32 gpu_id)
{
    return procfs_test ? nvkms_is_gpu_lost(gpu_id) : nv.gpu_lost;
}
static void free_device(struct NvKmsKapiDevice *device)
{
    if (procfs_test && stock_run) {
        stockKmsFreeDevice(device);
    } else if (procfs_test) {
        KmsFreeDevice(device);
    }
    device->live = 0;
}
static bool is_vidmem(struct NvKmsKapiMemory *memory) { return false; }
static bool get_memory_pages(struct NvKmsKapiDevice *device, struct NvKmsKapiMemory *memory,
                             NvU64 **pages, NvU32 *count)
{
    assert(device->live);
    page_queries++;
    *count = 1;
    *pages = page_array;
    return true;
}
static const int nv_gem_nvkms_memory_ops;
static void nv_drm_gem_object_init(struct nv_drm_device *dev, struct nv_drm_gem_object *gem,
                                   const int *gem_ops, uint64_t size,
                                   struct NvKmsKapiMemory *memory)
{
    gem->nv_dev = dev;
    gem->pMemory = memory;
}

static const struct {
    void (*releaseOwnership)(struct NvKmsKapiDevice *);
    void (*signalDisplaySemaphore)(struct NvKmsKapiDevice *, NvU32);
    int (*registerSemaphoreSurfaceCallback)(struct NvKmsKapiDevice *, void *,
                                            void *, void *, int, NvU64, NvU64, void *);
    bool (*declareEventInterest)(struct NvKmsKapiDevice *, int);
    void (*freeDevice)(struct NvKmsKapiDevice *);
    bool (*isVidmem)(struct NvKmsKapiMemory *);
    bool (*getMemoryPages)(struct NvKmsKapiDevice *, struct NvKmsKapiMemory *,
                           NvU64 **, NvU32 *);
    void (*unregisterSemaphoreSurfaceCallback)(struct NvKmsKapiDevice *, void *, int,
                                               NvU64, struct NvKmsKapiSemaphoreSurfaceCallback *);
    void (*freeSemaphoreSurface)(struct NvKmsKapiDevice *, void *);
    bool (*isDeviceLost)(NvU32);
} ops = { release_ownership, signal_display, register_semsurf,
          declare_events, free_device, is_vidmem, get_memory_pages,
          unregister_semsurf, free_semsurf, is_device_lost },
  *nvKms = &ops;

#include "driver-functions.h"

static void complete_pending(void)
{
    struct nv_drm_plane_fence_cb_data plane = { .nv_dev = &nv };
    struct list_head plane_fences = { .next = &plane.entry, .prev = &plane.entry };
    struct dma_fence fence = { .refs = 1 };
    struct nv_drm_semsurf_fence_ctx ctx = { .base.nv_dev = &nv };
    struct nv_drm_sync_fd_wait_data wait = { .ctx = &ctx };
    void *saved = current;

    plane.entry.next = plane.entry.prev = &plane_fences;
    in_irq = true;
    __nv_drm_plane_fence_cb(&fence, &plane.dma_fence_cb);
    in_irq = false;
    current = &wait; /* The semsurf worker runs in a different task. */
    __nv_drm_semsurf_wait_fence_work_cb(&wait);
    current = saved;
}

static void drm_atomic_helper_shutdown(struct drm_device *dev)
{
    int idx;

    shutdowns++;
    if (!stock_run) {
        shutdown_admitted = nv_drm_dev_enter(dev, &idx);
        if (shutdown_admitted)
            nv_drm_dev_exit(dev, idx);

        in_irq = true;
        shutdown_irq_admitted = nv_drm_dev_enter(dev, &idx);
        if (shutdown_irq_admitted)
            nv_drm_dev_exit(dev, idx);
        in_irq = false;
    }
    complete_pending();
}

static void finish_ordinary_reader(void)
{
    assert(ordinary_active);
    ordinary_active = false;
    nv_drm_dev_exit(&drm, ordinary_idx);
}

/* Linux 7.4 drm_mode_rmfb uses a worker for an active framebuffer. */
static void drm_client_dev_unregister(struct drm_device *dev)
{
    void *saved = current;
    int idx;

    if (!client_fb_active)
        return;
    current = &client_commits;
    if (stock_run || nv_drm_dev_enter(dev, &idx)) {
        client_commits++;
        client_fb_active = false;
        if (!stock_run)
            nv_drm_dev_exit(dev, idx);
    } else {
        client_warnings++;
    }
    current = saved;
}

static void core_remove(struct drm_device *dev, bool unplug)
{
    struct nv_drm_gem_nvkms_memory memory = { .base.nv_dev = &nv };
    struct vm_area_struct vma = { 0 };
    struct vm_fault fault = { 0 };

    core_removals++;
    drained_before_core = !ordinary_active;
    dev->unplugged = unplug;
    if (ordinary_active)
        finish_ordinary_reader();
    drm_client_dev_unregister(dev);
    if (!stock_run) {
        fault_at_core_removal = __nv_drm_gem_nvkms_handle_vma_fault(&memory.base, &vma, &fault);
        assert(completion_active);
        nv_drm_dev_exit(dev, completion_idx);
        completion_active = false;
    }
    complete_pending();
}

static void drm_dev_unregister(struct drm_device *dev) { core_remove(dev, false); }
static void drm_dev_unplug(struct drm_device *dev)
{
    if (check_lifetime) {
        assert(nv.gpu_lost);
        if (drm_srcu_readers)
            pm_no_wake("DRM unplug is waiting for a sibling's SRCU reader");
        dev->unplugged = true;
        drm_client_dev_unregister(dev);
    } else {
        core_remove(dev, true);
    }
}

static bool check(bool condition, const char *claim, const char *result)
{
    printf("%s %s: %s\n", claim, condition ? "PASS" : "FAIL", result);
    return condition;
}

static bool test_completions(void)
{
    drm.unplugged = true;
    nv.hasFramebufferConsole = true;
    nv_drm_dev_unload(&drm);
    bool ok = check(shutdowns == 1 && releases == 1 &&
                    plane_signals == 2 && semsurf_signals == 2,
                    "C7/O2", "healthy shutdown delivers stock plane and semsurf completions");
    ok = check(revocations == 0, "A3", "healthy unload adds no mapping revocation") && ok;

    kapi.live = 1;
    nv.pDevice = &kapi;
    nv.gpu_lost = true;
    nv.readers_stopped = false;
    plane_signals = semsurf_signals = 0;
    complete_pending();
    nv_drm_dev_unload(&drm);
    return check(shutdowns == 1 && releases == 1 &&
                 plane_signals == 0 && semsurf_signals == 0,
                 "C7", "confirmed loss skips shutdown and suppresses completions") && ok;
}

static bool test_fault(void)
{
    struct nv_drm_gem_nvkms_memory memory = { .base.nv_dev = &nv };
    struct vm_area_struct vma = { 0 };
    struct vm_fault fault = { 0 };

    vm_fault_t stock = stock__nv_drm_gem_nvkms_handle_vma_fault(&memory.base, &vma, &fault);
    bool ok = check(__nv_drm_gem_nvkms_handle_vma_fault(&memory.base, &vma, &fault)
                    == stock && pfn_inserts == 2,
                    "A3", "healthy fault inserts its PFN as in stock");
    nv.readers_stopped = true;
    ok = check(__nv_drm_gem_nvkms_handle_vma_fault(&memory.base, &vma, &fault)
               == VM_FAULT_SIGBUS && pfn_inserts == 2,
               "A3", "closed admission returns SIGBUS without inserting a PFN") && ok;
    nv.readers_stopped = false;
    nv.gpu_lost = true;
    nv_drm_dev_unload(&drm);
    return check(revocations == 1 && !retired_before_revoke,
                 "A3", "unload revokes user PTEs before retiring KAPI memory") && ok;
}

static bool test_page_access(void)
{
    struct nv_drm_gem_nvkms_memory memory = { .base.nv_dev = &nv };
    struct nv_drm_gem_nvkms_memory stock = { .base.nv_dev = &nv };
    struct nv_drm_gem_nvkms_memory empty = { .base.nv_dev = &nv };
    struct NvKmsKapiMemory kapi_memory;
    struct sg_table *stock_sg, *stock_empty;
    int stock_ret;

    page_array[0] = (uintptr_t)&ram;
    stock_ret = stock__nv_drm_nvkms_gem_obj_init(&nv, &stock, &kapi_memory, PAGE_SIZE);
    stock_sg = stock__nv_drm_gem_nvkms_memory_prime_get_sg_table(&stock.base);
    stock_empty = stock__nv_drm_gem_nvkms_memory_prime_get_sg_table(&empty.base);
    bool ok = check(__nv_drm_nvkms_gem_obj_init(&nv, &memory, &kapi_memory, PAGE_SIZE)
                    == stock_ret && stock_ret == 0 && page_queries == 2 &&
                    memory.pages == stock.pages && memory.pages_count == stock.pages_count &&
                    __nv_drm_gem_nvkms_memory_prime_get_sg_table(&memory.base) == stock_sg &&
                    __nv_drm_gem_nvkms_memory_prime_get_sg_table(&empty.base) == stock_empty &&
                    sg_builds == 2,
                    "C8", "healthy page queries and sg tables match stock");

    drm.unplugged = true;
    ok = check(__nv_drm_gem_nvkms_memory_prime_get_sg_table(&memory.base)
               == ERR_PTR(-ENODEV) && sg_builds == 2,
               "C8", "DRM unplug refuses a new sg table") && ok;
    ok = check(__nv_drm_nvkms_gem_obj_init(&nv, &empty, &kapi_memory, PAGE_SIZE)
               == -ENODEV && page_queries == 2,
               "C8", "DRM unplug refuses a new backing-page query") && ok;
    drm.unplugged = false;

    nv.gpu_lost = true;
    ok = check(__nv_drm_nvkms_gem_obj_init(&nv, &empty, &kapi_memory, PAGE_SIZE)
               == -ENODEV && page_queries == 2,
               "C8", "published loss blocks a new backing-page query") && ok;
    ok = check(__nv_drm_gem_nvkms_memory_prime_get_sg_table(&memory.base)
               == ERR_PTR(-ENODEV) && sg_builds == 2,
               "C8", "published loss blocks a new sg table before retirement") && ok;

    nv_drm_dev_unload(&drm);
    return check(__nv_drm_gem_nvkms_memory_prime_get_sg_table(&memory.base)
                 == ERR_PTR(-ENODEV) && sg_builds == 2,
                 "C8", "retired memory cannot be used to build a new sg table") && ok;
}

static bool test_removal(bool unplug, bool fbdev)
{
    unsigned int stock_plane, stock_semsurf, stock_shutdowns, stock_releases;
    unsigned int stock_removals;
    bool ok;

    nv.hasFramebufferConsole = fbdev;
    client_fb_active = fbdev;
    stock_run = true;
    listed = &nv;
    if (unplug)
        stocknv_drm_remove(0);
    else
        stocknv_drm_remove_devices();
    stock_plane = plane_signals;
    stock_semsurf = semsurf_signals;
    stock_shutdowns = shutdowns;
    stock_releases = releases;
    stock_removals = core_removals;

    plane_signals = semsurf_signals = shutdowns = releases = core_removals = 0;
    stock_run = false;
    client_fb_active = fbdev;
    kapi.live = 1;
    nv.pDevice = &kapi;
    drm.unplugged = false;
    listed = &nv;
    ordinary_active = nv_drm_dev_enter(&drm, &ordinary_idx);
    completion_active = nv_drm_completion_enter(&drm, &completion_idx);
    assert(ordinary_active && completion_active);
    if (unplug)
        nv_drm_remove(0);
    else
        nv_drm_remove_devices();

    ok = check(shutdowns == stock_shutdowns && releases == stock_releases &&
               plane_signals == stock_plane && semsurf_signals == stock_semsurf &&
               core_removals == stock_removals && !kapi.live && gets == 0,
               "F2", "powered removal keeps stock shutdown, completions and core removal");
    if (fbdev)
        ok = check(shutdown_admitted && !shutdown_irq_admitted,
                   "F2", "only the shutdown task bypasses the ordinary gate") && ok;
    if (fbdev)
        ok = check(client_commits == 2 && !client_warnings,
                   "A1", "powered fbdev removal commits once on stock and patched") && ok;

    ok = check(drained_before_core == unplug && revocations == 0 &&
               fault_at_core_removal == (unplug ? VM_FAULT_SIGBUS : VM_FAULT_NOPAGE),
               "F2", "unplug drains ordinary readers; unregister preserves admission and revocation") && ok;
    return ok;
}

static bool test_wait_retirement(void)
{
    struct nv_drm_semsurf_fence_ctx stock = { .base.nv_dev = &nv };
    struct nv_drm_semsurf_fence_ctx ctx = { .base.nv_dev = &nv };
    struct nv_drm_sync_fd_wait_data wait = { .ctx = &ctx };
    struct dma_fence fence = { .callback = &wait.dma_fence_cb, .refs = 2 };

    stock__nv_drm_semsurf_fence_ctx_destroy(&stock.base);
    wait.fence = &fence;
    wait.pending_node.next = wait.pending_node.prev = &ctx.pending_waits;
    ctx.pending_waits.next = ctx.pending_waits.prev = &wait.pending_node;
    __nv_drm_semsurf_release_kapi(&ctx.base.kapi, &kapi);
    bool ok = check(ctx.worker == stock.worker && ctx.timer.kernel_timer == stock.timer.kernel_timer &&
                    semsurf_releases == 2 && forced_completions == 2,
                    "F2", "semsurf retirement keeps stock worker, timer and surface teardown");
    return check(list_empty(&ctx.pending_waits) && !fence.callback && fence.refs == 1,
                 "F2", "powered KAPI retirement detaches the external wait and drops its fence reference") && ok;
}

static bool test_loss_lifetime(bool file_open, bool fbdev)
{
    check_lifetime = true;
    drm.refs = file_open ? 2 : 1; /* Allocation, and optionally an open file. */
    listed = &nv;
    nv.gpu_lost = true;
    nv.hasFramebufferConsole = client_fb_active = fbdev;
    nv_drm_remove(0);

    if (file_open) {
        assert(drm.refs == 1 && drm.private == &nv);
        drm_dev_put(&drm);
    }
    bool ok = check(revocations == 1 && !kapi.live && final_puts == 1 &&
                 !drm.refs && !drm.private && !shutdowns && !releases && gets == 0,
                 "H5", "DRM unload uses the allocation reference and lets the last put release private state");
    if (fbdev)
        ok = check(!client_warnings && !client_commits && !client_fb_active, "A1",
                   "lost fbdev drops scanout without a remove-fb commit") && ok;
    return ok;
}

static void prepare_procfs_test(struct nvkms_per_open *open)
{
    *open = (struct nvkms_per_open) {
        .type = NVKMS_CLIENT_KERNEL_SPACE, .data = open, .gpu_id = 42,
        .u.kernel.events.device = &kapi,
    };
    kapi = (struct NvKmsKapiDevice) {
        .live = 1, .pKmsOpen = open, .hKmsDevice = 1, .hKmsDisp = 1,
        .eventCallback = open, .notifier.hKmsHandle = 1, .gpuId = open->gpu_id,
    };
    nv.pDevice = &kapi;
    nv.gpu_info.gpu_id = open->gpu_id;
    nv.readers_stopped = false;
    pm_wake_sent = false;
    pm_timeouts = 0;
    procfs_test = true;
}

static long drm_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
    struct nv_drm_device *nv_dev = to_nv_device(file->private_data->minor->dev);
    struct NvKmsKapiAllocateMemoryParams params = {
        .useVideoMemory = true, .size = PAGE_SIZE,
    };

    assert(stock_run || nv_dev->readers);
    /* Model DRM dispatch to the real KAPI allocation and its failure return. */
    return (stock_run ? stockAllocateMemory : AllocateMemory)(nv_dev->pDevice, &params)
        ? 0 : -EINVAL;
}

static bool test_procfs_ioctl(bool loss, bool compat)
{
    static struct nvkms_per_open open;
    struct drm_minor minor = { .dev = &drm };
    struct drm_file file_priv = { .minor = &minor };
    struct file file = { .private_data = &file_priv };

    if (!loss) {
        prepare_procfs_test(&open);
        pm_task.flags = 0;
        pm_race = PM_IOCTL_HEALTHY;
        stock_run = true;
        stocknvkms_suspend(0);
        assert(!drm_ioctl(&file, 0, 0) && pm_reads == 1 && !pm_writer);
        pm_reads = 0;
        assert(pm_allocs == 1);
        pm_allocs = 0;
    }

    prepare_procfs_test(&open);
    stock_run = false;
    pm_task.flags = 0;
    pm_race = loss ? PM_IOCTL_LOSS : PM_IOCTL_HEALTHY;
    nvkms_suspend(0);
    if (setjmp(pm_blocked))
        return check(false, "J3", pm_wait_site);

    long ret = (compat ? nv_drm_compat_ioctl : nv_drm_ioctl)(&file, 0, 0);
    assert(!nv.readers && !drm_srcu_readers && !pm_task.flags);
    if (!loss)
        return check(ret == 0 && pm_reads == 1 && !pm_writer &&
                     pm_allocs == 1,
                     "J3", "healthy ioctl waits through procfs suspend and completes as in stock");

    assert(ret == -EINVAL && pm_lost && pm_writer && !pm_reads && pm_timeouts == 2 &&
           !pm_allocs && pm_notify_freezer && pm_handles_freed == 1);
    check_lifetime = true;
    drm.refs = 1;
    listed = &nv;
    device_mutex = true;
    nv_drm_remove(42);
    return check(!kapi.live && !drm.private && pm_writer && !pm_resumes,
                 "J3", "ioctl unwinds after loss so PCI unbind finishes before device resume and thaw");
}

static bool test_procfs_sibling_reader(void)
{
    static struct nvkms_per_open open;
    struct drm_device sibling = { 0 };
    struct nv_drm_device sibling_nv = { .dev = &sibling };
    int idx;

    prepare_procfs_test(&open);
    nvkms_suspend(0);
    sibling.private = &sibling_nv;
    assert(nv_drm_dev_enter(&sibling, &idx));
    check_lifetime = true;
    drm.refs = 1;
    listed = &nv;
    device_mutex = true;
    pm_lost = true;
    if (setjmp(pm_blocked))
        return check(false, "J3", pm_wait_site);
    nv_drm_remove(42);
    assert(sibling_nv.readers == 1 && pm_writer);
    nv_drm_dev_exit(&sibling, idx);
    return check(!kapi.live && !drm.private && !sibling_nv.readers,
                 "J3", "healthy sibling reader can wait for PM while the lost GPU unplugs");
}

static bool test_procfs_healthy(void)
{
    struct nvkms_per_open open;
    unsigned int reads, calls[sizeof(pm_ioctls) / sizeof(pm_ioctls[0])];

    prepare_procfs_test(&open);
    stock_run = true;
    stocknvkms_suspend(0);
    assert(pm_writer);
    stocknvkms_resume(0);
    stocknv_drm_dev_unload(&drm);
    reads = pm_reads;
    memcpy(calls, pm_ioctls, sizeof(calls));

    prepare_procfs_test(&open);
    stock_run = false;
    pm_reads = pm_suspends = pm_resumes = pm_flushes = 0;
    memset(pm_ioctls, 0, sizeof(pm_ioctls));
    nvkms_suspend(0);
    assert(pm_writer);
    nvkms_resume(0);
    nv_drm_dev_unload(&drm);

    /* The current DRM unload also explicitly drains the registered vblank callback. */
    assert(pm_ioctls[NVKMS_IOCTL_UNREGISTER_VBLANK_INTR_CALLBACK] == 1);
    pm_ioctls[NVKMS_IOCTL_UNREGISTER_VBLANK_INTR_CALLBACK]--;
    return check(pm_suspends == 1 && pm_resumes == 1 && !pm_writer &&
                 pm_reads == reads + 1 && !memcmp(calls, pm_ioctls, sizeof(calls)) &&
                 !pm_readers && pm_closes == 2 && pm_flushes == 1 && !kapi.live,
                 "J2", "healthy procfs resume and orderly KAPI teardown use stock PM locking");
}

static bool test_procfs_loss(void)
{
    static struct nvkms_per_open open;

    prepare_procfs_test(&open);
    nvkms_suspend(0);
    nvkms_suspend(42);
    pm_lost = true;
    nv.gpu_lost = true;
    check_lifetime = true;
    drm.refs = 1;
    listed = &nv;
    device_mutex = true;
    if (setjmp(pm_blocked)) {
        printf("J2 FAIL: confirmed-loss removal waited at %s with the procfs writer held\n",
               pm_wait_site);
        return false;
    }

    nv_drm_remove(42);
    assert(pm_writer && pm_reads == 0 && pm_resumes == 0 && pm_closes == 1 &&
           pm_flushes == 0 && drm.private == NULL && !kapi.live);
    assert(pm_ioctls[NVKMS_IOCTL_UNREGISTER_SURFACE] == 2 &&
           pm_ioctls[NVKMS_IOCTL_FREE_DEVICE] == 1 &&
           pm_ioctls[NVKMS_IOCTL_UNREGISTER_VBLANK_INTR_CALLBACK] == 1);
    assert(queued_item && pm_opens_freed == 0);
    nvkms_kapi_event_kthread_q_callback(&open);
    assert(pm_task.flags == PF_NOFREEZE);

    device_mutex = false;
    nvkms_resume(42);
    assert(pm_writer);
    nvkms_resume(0);
    queued_item->run(queued_item->arg);

    return check(!pm_writer && pm_opens_freed == 1 && pm_events == 0,
                 "J2", "confirmed-loss unplug completes before the procfs resume unlock");
}

static bool test_procfs_worker(int schedule)
{
    struct nvkms_per_open open;

    if (schedule != PM_LATE_LOSS) {
        prepare_procfs_test(&open);
        stock_run = true;
        pm_race = schedule;
        stocknvkms_suspend(0);
        nvKmsKapiHandleEventQueueChange(&kapi);
        assert(pm_events == 1 && pm_reads == 1 && !pm_writer && !pm_readers);
    }

    prepare_procfs_test(&open);
    stock_run = false;
    pm_events = pm_reads = 0;
    pm_race = schedule;
    nvkms_suspend(0);
    if (setjmp(pm_blocked))
        return check(false, "J3", pm_wait_site);

    nvkms_kapi_event_kthread_q_callback(&open);
    assert(pm_task.flags == PF_NOFREEZE);
    if (schedule == PM_RWSEM_RACE || schedule == PM_LATE_LOSS)
        assert(pm_timeouts == 2);
    if (schedule == PM_LATE_LOSS)
        return check(pm_lost && pm_writer && !pm_events && !pm_reads && !pm_readers,
                     "J3", "KAPI worker sees late GPU loss without a private wakeup");

    return check(pm_events == 1 && pm_reads == 1 && !pm_writer && !pm_readers,
                 "J3", "healthy KAPI worker matches stock when PM becomes readable");
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    drm.private = &nv;
    current = &drm;

    if (!strcmp(argv[1], "C7")) return !test_completions();
    if (!strcmp(argv[1], "A3")) return !test_fault();
    if (!strcmp(argv[1], "C8")) return !test_page_access();
    if (!strcmp(argv[1], "Unplug")) return !test_removal(true, false);
    if (!strcmp(argv[1], "UnplugFbdev")) return !test_removal(true, true);
    if (!strcmp(argv[1], "Unregister")) return !test_removal(false, false);
    if (!strcmp(argv[1], "WaitRetirement")) return !test_wait_retirement();
    if (!strcmp(argv[1], "Loss")) return !test_loss_lifetime(false, false);
    if (!strcmp(argv[1], "LossOpen")) return !test_loss_lifetime(true, false);
    if (!strcmp(argv[1], "FbdevLoss")) return !test_loss_lifetime(false, true);
    if (!strcmp(argv[1], "ProcfsHealthy")) return !test_procfs_healthy();
    if (!strcmp(argv[1], "ProcfsLoss")) return !test_procfs_loss();
    if (!strcmp(argv[1], "ProcfsMissedWake")) return !test_procfs_worker(PM_RWSEM_RACE);
    if (!strcmp(argv[1], "ProcfsWorkerHealthy")) return !test_procfs_worker(PM_NORMAL_WAKE);
    if (!strcmp(argv[1], "ProcfsLateLoss")) return !test_procfs_worker(PM_LATE_LOSS);
    if (!strcmp(argv[1], "ProcfsIoctlLoss")) return !test_procfs_ioctl(true, false);
    if (!strcmp(argv[1], "ProcfsIoctlHealthy")) return !test_procfs_ioctl(false, false);
    if (!strcmp(argv[1], "ProcfsCompatIoctlLoss")) return !test_procfs_ioctl(true, true);
    if (!strcmp(argv[1], "ProcfsCompatIoctlHealthy")) return !test_procfs_ioctl(false, true);
    if (!strcmp(argv[1], "ProcfsSiblingReader")) return !test_procfs_sibling_reader();
    return 2;
}
