/* SPDX-License-Identifier: MIT */

#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef bool NvBool;
typedef unsigned int NvU32;
typedef unsigned long long NvU64;
typedef int nvidia_stack_t;
typedef int NV_STATUS;
typedef int nv_pm_action_t;
typedef struct {
    NvU32 gpu_id, flags;
    bool is_external_gpu, thunderbolt_attached;
    bool pci_removable;
    NvU32 external_gpu_status;
    bool is_pm_unsupported, preserve_vidmem_allocations, d0_state_in_suspend;
} nv_state_t;
typedef struct gpu OBJGPU;
typedef void OBJCL;
struct gpu {
    nv_state_t *nv;
    bool gsp, external;
    unsigned int property_writes;
    void (*setProperty)(OBJGPU *, int, NvBool);
};
typedef struct {
    void (*remove)(NvU32);
    void (*gpu_lost)(NvU32);
    void (*gpu_detached)(NvU32);
    void (*suspend)(NvU32);
    void (*resume)(NvU32);
} nvidia_modeset_callbacks_t;

enum pci_channel_state {
    pci_channel_io_normal,
    pci_channel_io_frozen,
    pci_channel_io_perm_failure,
};
struct completion { bool done; };
struct work_struct { void (*run)(struct work_struct *); };
enum { NODE_ACTIVE_LIMIT = 2 };
struct workqueue_struct {
    bool allocated;
    unsigned int active, blocked, pending;
};
struct pci_driver { const int *err_handler; };
struct pci_dev {
    void *dev, *drvdata;
    unsigned int devfn, refs;
    bool released;
    enum pci_channel_state error_state;
};
struct device { struct pci_dev *pci; };

typedef struct {
    struct pci_dev *pci_dev;
    nv_state_t nv;
    NvU64 modeset_suspend_generation;
    unsigned int suspend_count;
    bool dma_buf_revoked, dma_buf_orderly_detached, open_q_stopped;
    unsigned int usage_count, ldata_lock;
    unsigned int dma_buf_rm_lock, dma_buf_exports_lock;
} nv_linux_state_t;

struct list_head { bool linked; };
typedef struct {
    nv_state_t *nv;
    unsigned int refs, num_objects, attached_size;
    bool static_phys_addrs, fence_pending;
    struct { unsigned int phys_refcount; } handles[1];
    struct list_head export_entry;
    int h_client, h_device, h_subdevice;
    void *mig_info;
    struct dma_buf *dmabuf;
    int lock;
} nv_dma_buf_file_private_t;
struct dma_buf { nv_dma_buf_file_private_t *priv; };
struct nv_dma_buf_cpu_mapping {
    nv_dma_buf_file_private_t *priv;
    struct list_head entry;
    unsigned int refs;
    void *mm;
};
struct vm_area_struct { struct nv_dma_buf_cpu_mapping *mapping; };

enum phase { OPEN_QUEUE, MODESET, DEVICES_LOCK, LDATA_LOCK, REVOKE, PHASES };

static unsigned long jiffies, costs[PHASES], queued_at, worker_elapsed, started_at;
static unsigned int warnings, loss_calls, remove_calls, detach_calls;
static unsigned int stale_pci_reads;
static unsigned int suspend_counter, survivor_resumes, lost_resume_calls;
static bool notified, revoked, tracked, pci_disabled, published, running_worker;
static bool lose_on_open_drain;
static unsigned int removal_warns, waits;
static struct pci_dev *forget_during_delay, *close_during_delay;
static nv_linux_state_t *live_gpu;
static bool NVreg_EnableSurpriseRemoval = true;
static nv_dma_buf_file_private_t *native_export;
static struct workqueue_struct revoke_queue = { .allocated = true };
static struct workqueue_struct notify_queue = { .allocated = true };
static struct workqueue_struct *nv_pci_revoke_wq = &revoke_queue;
static struct workqueue_struct *nv_pci_notify_wq = &notify_queue;
static struct work_struct *queued_work;
static struct workqueue_struct *queued_on;
static struct dma_buf *final_put_before_worker;
static bool queue_stalled_importers, flush_blocked;
static unsigned int fence_drains, early_fence_drops;
static void nv_dma_buf_release(struct dma_buf *buf);
static const nvidia_modeset_callbacks_t *nv_modeset_callbacks;
static NvU64 nv_modeset_callback_generation;
static unsigned int nv_modeset_remove_lock, devices_lock;
static int NVreg_RegisterPCIDriver = 1, NVreg_EnablePCIeErrorRecovery;
static const int nv_pci_error_handlers;
static bool nv_pci_driver_registration_in_progress, nv_pci_reprobe_stopping;
static struct pci_driver nv_pci_driver;
static struct list_head nv_pci_deferred_probes;
static struct work_struct nv_pci_reprobe_work;
static unsigned int fail_queue_alloc;
static int registration_error;
static unsigned int queue_allocs, queue_destroys, registrations, unregistrations, probe_waits;

#define HZ 1
#define WQ_UNBOUND 1
#define NV_FLAG_IN_SURPRISE_REMOVAL 1u
#define NV_FLAG_INITIALIZED 2u
#define NV_FLAG_PERSISTENT_SW_STATE 4u
#define NV_FLAG_SUSPENDED 8u
#define NV_OK 0
#define NV_ERR_NOT_SUPPORTED 1
#define NV_PM_ACTION_STANDBY 0
#define NV_PM_ACTION_RESUME 1
#define NV_DEV_PRINTF(...) ((void)0)
#define NV_TRUE true
#define NV_FALSE false
#define NV_STATE_PTR(nvl) (&(nvl)->nv)
#define NV_VMA_PRIVATE(vma) ((vma)->mapping)
#define NV_GET_NVL_FROM_NV_STATE(state) container_of(state, nv_linux_state_t, nv)
#define NV_GET_NV_STATE(gpu) ((gpu)->nv)
#define portAtomicSetU32(field, value) (*(field) = (value))
#define READ_ONCE(field) (field)
#define WRITE_ONCE(field, value) ((field) = (value))
#define smp_load_acquire(field) (*(field))
#define smp_store_release(field, value) (*(field) = (value))
#define INIT_WORK_ONSTACK(work, fn) ((work)->run = (fn))
#define container_of(ptr, type, field) ((type *)((char *)(ptr) - offsetof(type, field)))
#define time_before(a, b) ((a) < (b))
#define atomic64_read(count) (*(count))
#define NV_PCI_DOMAIN_NUMBER(pci) 0
#define NV_PCI_BUS_NUMBER(pci) 0
#define NV_PCI_SLOT_NUMBER(pci) 0
#define PCI_FUNC(devfn) (devfn)
#define nv_printf(...) ((void)0)
#define WARN_ON(value) do { if (value) removal_warns++; } while (0)

static void os_delay(int ms)
{
    assert(ms == 500 && !devices_lock);
    waits++;
    if (forget_during_delay) {
        forget_during_delay->drvdata = NULL;
    } else {
        assert(close_during_delay);
        nv_linux_state_t *nvl = close_during_delay->drvdata;
        assert(nvl->usage_count == 1 && !nvl->ldata_lock);
        if (native_export != NULL) {
            /* Model the final export close while its backing is still live. */
            assert(native_export->nv == &nvl->nv && !pci_disabled);
            native_export->export_entry.linked = false;
            native_export->refs = 0;
        }
        nvl->usage_count--;
    }
}
static void init_completion(struct completion *c) { c->done = false; }
static void complete(struct completion *c) { c->done = true; }
static void up(unsigned int *lock) { assert(*lock == 1); *lock = 0; }
static void down_read(unsigned int *lock) { assert(*lock == 0); *lock = 1; }
static void up_read(unsigned int *lock) { up(lock); }
static bool down_read_trylock(unsigned int *lock) { down_read(lock); return true; }
static void down_write(unsigned int *lock) { down_read(lock); }
static void up_write(unsigned int *lock) { up(lock); }
static void spin_lock(unsigned int *lock) { down_read(lock); }
static void spin_unlock(unsigned int *lock) { up(lock); }
static void *pci_get_drvdata(struct pci_dev *pdev) { return pdev->drvdata; }
static bool dev_is_pci(struct device *dev) { return dev->pci != NULL; }
static struct pci_dev *to_pci_dev(struct device *dev) { return dev->pci; }
static void *dev_get_drvdata(struct device *dev) { assert(!dev); return NULL; }
static bool nv_dev_needs_vidmem_preservation(nv_state_t *nv)
{
    return nv->preserve_vidmem_allocations;
}
static void pci_save_state(struct pci_dev *dev) { (void)dev; }
static NV_STATUS power_status;
static unsigned int power_calls;
static NV_STATUS nv_power_management(nv_state_t *nv, nv_pm_action_t action)
{
    assert(NV_GET_NVL_FROM_NV_STATE(nv)->ldata_lock);
    assert(action == NV_PM_ACTION_STANDBY || action == NV_PM_ACTION_RESUME);
    power_calls++;
    return power_status;
}
static inline bool pci_dev_is_disconnected(const struct pci_dev *pdev)
{
    /* Keep the storage readable in the harness so it can report a stale access. */
    if (pdev->released)
        stale_pci_reads++;
    return pdev->error_state == pci_channel_io_perm_failure;
}

static inline struct pci_dev *pci_dev_get(struct pci_dev *pdev)
{
    assert(pdev->refs && !pdev->released);
    pdev->refs++;
    return pdev;
}

static void advance(enum phase phase)
{
    if (running_worker) {
        worker_elapsed += costs[phase];
        if (jiffies < queued_at + worker_elapsed)
            jiffies = queued_at + worker_elapsed;
    } else if (phase == OPEN_QUEUE) {
        jiffies += costs[phase];
    }
}

static void down(unsigned int *lock)
{
    assert(*lock == 0);
    if (running_worker && !tracked)
        advance(lock == &devices_lock ? DEVICES_LOCK : LDATA_LOCK);
    *lock = 1;
}

#define LOCK_NV_LINUX_DEVICES() down(&devices_lock)
#define UNLOCK_NV_LINUX_DEVICES() up(&devices_lock)

static nv_linux_state_t *find_gpu_by_key_locked(NvU32 gpu_id, const void *uuid)
{
    assert(devices_lock && !uuid && live_gpu && live_gpu->nv.gpu_id == gpu_id);
    down(&live_gpu->ldata_lock);
    return live_gpu;
}

static int nv_open_device(nv_state_t *nv, nvidia_stack_t *sp)
{
    assert(!sp && NV_GET_NVL_FROM_NV_STATE(nv)->ldata_lock);
    NV_GET_NVL_FROM_NV_STATE(nv)->usage_count++;
    return 0;
}

static NV_STATUS rm_set_external_kernel_client_count(nvidia_stack_t *sp, nv_state_t *nv,
                                                     bool add)
{
    assert(!sp && nv == &live_gpu->nv && add);
    return NV_OK;
}

static struct workqueue_struct *alloc_workqueue(const char *name, int flags, int max_active)
{
    struct workqueue_struct *queue = strcmp(name, "nv-pci-revoke") == 0 ?
                                    &revoke_queue : &notify_queue;

    assert(flags == WQ_UNBOUND && max_active == 0 && !queue->allocated);
    if (++queue_allocs == fail_queue_alloc)
        return NULL;
    queue->allocated = true;
    return queue;
}

static void destroy_workqueue(struct workqueue_struct *queue)
{
    assert(queue->allocated && !queue->active && !queue->pending);
    queue_destroys++;
    queue->allocated = false;
}

static int pci_register_driver(struct pci_driver *driver)
{
    assert(driver == &nv_pci_driver && nv_pci_driver_registration_in_progress);
    registrations++;
    return registration_error;
}

static void nv_pci_wait_for_probe_complete(void) { probe_waits++; }

static void pci_unregister_driver(struct pci_driver *driver)
{
    assert(driver == &nv_pci_driver && !nv_pci_driver_registration_in_progress);
    unregistrations++;
}

static bool list_empty(const struct list_head *list) { return !list->linked; }

static void schedule_work(struct work_struct *work)
{
    assert(work == &nv_pci_reprobe_work && nv_pci_reprobe_stopping && devices_lock);
}

static void queue_work(struct workqueue_struct *queue, struct work_struct *work)
{
    assert(NVreg_EnableSurpriseRemoval && queue == &revoke_queue && queue->allocated);
    assert(queued_work == NULL && !notified && !pci_disabled);
    queued_work = work;
    queued_on = queue;
    queued_at = jiffies;
    if (final_put_before_worker != NULL)
        nv_dma_buf_release(final_put_before_worker);
}

static void dispatch_notifiers(struct workqueue_struct *queue)
{
    while (queue->pending && queue->active < NODE_ACTIVE_LIMIT) {
        queue->pending--;
        queue->active++;
        queue->blocked++;
    }
}

static void flush_work(struct work_struct *work)
{
    if (queued_work) {
        assert(work == queued_work && !pci_disabled);
        if (queued_on->active == NODE_ACTIVE_LIMIT) {
            /* Advance the model by allowing stalled callbacks to return. */
            flush_blocked = true;
            jiffies += 31;
            queued_on->active -= queued_on->blocked;
            queued_on->blocked = 0;
        }
        queued_work = NULL;
        queued_on->active++;
        running_worker = true;
        work->run(work);
        running_worker = false;
        queued_on->active--;
        dispatch_notifiers(queued_on);
    }
}

static void destroy_work_on_stack(struct work_struct *work)
{
    assert(work != queued_work);
}

static unsigned long wait_for_completion_timeout(struct completion *c, unsigned long budget)
{
    unsigned long work_time = costs[REVOKE];
    unsigned long elapsed = jiffies - started_at;

    assert(queued_work != NULL && !c->done);
    assert(budget == (elapsed < 30 ? 30 - elapsed : 0));
    if (queued_at == started_at) {
        for (int phase = OPEN_QUEUE; phase < REVOKE; phase++)
            work_time += costs[phase];
    }

    if (!budget || work_time > budget || queued_on->active == NODE_ACTIVE_LIMIT) {
        jiffies += budget;
        return 0;
    }

    flush_work(queued_work);
    assert(c->done);
    return budget;
}

static void dev_warn(void **dev, const char *message)
{
    (void)dev;
    (void)message;
    assert(jiffies >= started_at + 30 && !revoked && !pci_disabled);
    warnings++;
}

static void nv_linux_stop_open_q(nv_linux_state_t *nvl)
{
    if (nvl->open_q_stopped)
        return;

    assert(!devices_lock && !nvl->ldata_lock);
    advance(OPEN_QUEUE);
    nvl->open_q_stopped = true;
    if (lose_on_open_drain)
        nvl->pci_dev->error_state = pci_channel_io_perm_failure;
}

static int nv_kmem_cache_alloc_stack(nvidia_stack_t **sp)
{
    *sp = NULL;
    return 0;
}

static void nv_linux_remove_device_locked(nv_linux_state_t *nvl)
{
    assert(devices_lock && nvl->ldata_lock && nvl->open_q_stopped && remove_calls);
}

static void nv_linux_track_gpu_removal_locked(nv_linux_state_t *nvl)
{
    assert(devices_lock && nvl->ldata_lock && running_worker);
    assert(nvl->nv.flags & NV_FLAG_IN_SURPRISE_REMOVAL);
    tracked = true;
}

static void pm_vt_switch_unregister(void **dev) { (void)dev; }

static void rm_notify_gpu_removal(nvidia_stack_t *sp, nv_state_t *nv)
{
    assert(sp == NULL && nv->gpu_id == 42 && !revoked);
    assert((nv->flags & NV_FLAG_IN_SURPRISE_REMOVAL) ? tracked : devices_lock);
    notified = true;
}

static void list_del(struct list_head *entry)
{
    assert(entry->linked);
    entry->linked = false;
}
static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
static void list_del_init(struct list_head *entry) { list_del(entry); }
static void refcount_inc(unsigned int *refs) { assert(*refs); ++*refs; }
static void refcount_dec(unsigned int *refs) { assert(*refs); --*refs; }
static unsigned int refcount_read(const unsigned int *refs) { return *refs; }

static void nv_dma_buf_cpu_mapping_put(struct nv_dma_buf_cpu_mapping *mapping)
{
    refcount_dec(&mapping->refs);
}

static void nv_dma_buf_put_file_private(nv_dma_buf_file_private_t *priv)
{
    assert(priv->refs > 0);
    if (--priv->refs == 0 && priv->fence_pending)
        early_fence_drops++;
}

static void nv_dma_buf_put_phys_addresses(nv_dma_buf_file_private_t *priv, NvU32 i, NvU32 count)
{
    assert(i == 0 && count == 1 && priv->handles[0].phys_refcount);
    if (--priv->handles[0].phys_refcount == 0)
        assert(!pci_disabled);
}

static NV_STATUS nv_dma_buf_get_phys_addresses(nv_dma_buf_file_private_t *priv,
                                               NvU32 i, NvU32 count)
{
    assert(i == 0 && count == 1 && priv->lock && priv->handles[0].phys_refcount);
    priv->handles[0].phys_refcount++;
    return NV_OK;
}

static void nv_dma_buf_undup_mem_handles(nvidia_stack_t *sp, NvU32 i, NvU32 count,
                                       nv_dma_buf_file_private_t *priv)
{
    assert(!pci_disabled && sp == NULL && i == 0 && count == 1 && priv == native_export);
    priv->num_objects = priv->attached_size = 0;
}

static void rm_dma_buf_put_client_and_device(nvidia_stack_t *sp, nv_state_t *nv,
                                            int client, int device, int subdevice, void *mig)
{
    assert(!pci_disabled && sp == NULL && nv == native_export->nv);
    assert(client == 0 && device == 0 && subdevice == 0 && mig == NULL);
}

static void nv_dma_buf_dev_put(nv_state_t *nv, nvidia_stack_t *sp)
{
    nv_linux_state_t *nvl = NV_GET_NVL_FROM_NV_STATE(nv);

    assert(sp == NULL && nvl->usage_count == 1);
    nvl->usage_count--;
}

static void nv_dma_buf_revoke(nv_linux_state_t *nvl, nvidia_stack_t *sp,
                             unsigned long deadline, struct workqueue_struct *notify_wq)
{
    assert(nvl->dma_buf_revoked && notified && !pci_disabled);
    assert(running_worker && !devices_lock && !nvl->ldata_lock);
    assert(deadline == started_at + 30);
    assert(nvl->pci_dev->drvdata == nvl && sp == NULL);
    advance(REVOKE);
    if (queue_stalled_importers) {
        assert(notify_wq->allocated);
        notify_wq->pending += NODE_ACTIVE_LIMIT;
        dispatch_notifiers(notify_wq);
    }
    if (native_export != NULL && native_export->export_entry.linked) {
        if (native_export->fence_pending) {
            assert(jiffies < deadline && native_export->refs == 1);
            jiffies += 2;
            native_export->fence_pending = false;
            fence_drains++;
        }
        list_del(&native_export->export_entry);
        nv_dma_buf_put_file_private(native_export);
    }
    revoked = true;
}

static void nv_pci_finish_remove(nv_linux_state_t *nvl, nvidia_stack_t *sp, bool retired)
{
    assert(notified && !pci_disabled && !queued_work && !running_worker);
    assert(nvl->ldata_lock == 1 && nvl->pci_dev->drvdata == nvl);
    assert(sp == NULL);
    if (retired) {
        assert(revoked && tracked &&
               nvl->usage_count == (native_export == NULL || native_export->refs != 0));
        /* Hardware teardown can itself exceed the revoke diagnostic window. */
        jiffies += 40;
    } else {
        assert(!revoked && !tracked && devices_lock);
        UNLOCK_NV_LINUX_DEVICES();
    }
    nvl->pci_dev->drvdata = NULL;
    pci_disabled = retired || nvl->usage_count == 0;
    up(&nvl->ldata_lock);
}

static void on_lost(NvU32 id)
{
    assert(id == 42 && nv_modeset_remove_lock);
    loss_calls++;
}

static void on_remove(NvU32 id)
{
    assert(id == 42 && nv_modeset_remove_lock);
    advance(MODESET);
    remove_calls++;
}

static void on_detach(NvU32 id)
{
    assert(id == 42 && nv_modeset_remove_lock && !running_worker);
    detach_calls++;
}

static void on_suspend(NvU32 id)
{
    assert(id == 0 || id == 42 || id == 43);
    suspend_counter++;
}

static void on_resume(NvU32 id)
{
    assert(suspend_counter > 0);
    if (id == 42 && pci_disabled) {
        assert(detach_calls == 1 && pci_disabled && !devices_lock);
        lost_resume_calls++;
    }
    if (--suspend_counter == 0)
        survivor_resumes++;
}

static const nvidia_modeset_callbacks_t callbacks = {
    .remove = on_remove, .gpu_lost = on_lost, .gpu_detached = on_detach,
    .suspend = on_suspend, .resume = on_resume,
};

static void nv_linux_remove_minor_locked(nv_linux_state_t *nvl)
{
    assert(devices_lock && nvl->pci_dev->drvdata == NULL);
    assert(detach_calls == 1);
}

static void nv_linux_finish_gpu_removal(nv_linux_state_t *nvl, nvidia_stack_t *sp)
{
    assert(pci_disabled && !devices_lock && sp == NULL);
    assert(nvl->usage_count == (native_export == NULL || native_export->refs != 0));
    published = true;
}

static void nv_kmem_cache_free_stack(nvidia_stack_t *sp)
{
    assert(sp == NULL);
}

enum { PDB_PROP_GPU_IS_EXTERNAL_GPU, NV_LOG_LEVEL_NOTICE };

static NvBool RmCheckGspForExternalGpu(OBJGPU *gpu, OBJCL *cl)
{
    (void)cl;
    return gpu->gsp;
}

static void set_property(OBJGPU *gpu, int property, NvBool external)
{
    assert(property == PDB_PROP_GPU_IS_EXTERNAL_GPU);
    assert(external == NV_TRUE);
    gpu->property_writes++;
    gpu->external = external;
}

static void nv_dev_printf(nv_state_t *nv, int level, const char *format, ...)
{
    (void)nv;
    (void)level;
    assert(strcmp(format,
                  "eGPU classification: stock=%d thunderbolt=%d removable=%d -> reported=%d\n") == 0);
}

#include "deadline.inc"

static void test_generation(void)
{
    NvU64 absent = nvidia_modeset_remove(42, true);
    assert(nvidia_modeset_set_callbacks(&callbacks) == 0);
    nvidia_modeset_gpu_detached(42, absent, 0);
    assert(detach_calls == 0);

    NvU64 original = nvidia_modeset_remove(42, true);
    nvidia_modeset_gpu_detached(42, original, 0);
    assert(detach_calls == 1 && loss_calls == 1 && remove_calls == 1);

    assert(nvidia_modeset_set_callbacks(NULL) == 0);
    nvidia_modeset_gpu_detached(42, original, 0);
    assert(nvidia_modeset_set_callbacks(&callbacks) == 0);
    nvidia_modeset_gpu_detached(42, original, 0);
    assert(detach_calls == 1);

    NvU64 reloaded = nvidia_modeset_remove(42, true);
    nvidia_modeset_gpu_detached(42, reloaded, original);
    assert(detach_calls == 2 && loss_calls == 2 && remove_calls == 2);
}

static bool test_removal(enum pci_channel_state state, enum phase phase,
                         unsigned long cost, unsigned long orderly_open_cost)
{
    struct pci_dev pci = { .error_state = state };
    nv_linux_state_t gpu = { .pci_dev = &pci, .nv = { .gpu_id = 42 } };
    bool lost = state == pci_channel_io_perm_failure || orderly_open_cost != 0;
    unsigned long total = cost + orderly_open_cost;

    gpu.usage_count = lost ? 1 : 0;
    pci.drvdata = &gpu;
    started_at = jiffies;
    worker_elapsed = 0;
    for (int i = 0; i < PHASES; i++)
        costs[i] = i == (int)phase ? cost : 0;
    lose_on_open_drain = orderly_open_cost != 0;
    if (lose_on_open_drain)
        costs[OPEN_QUEUE] = orderly_open_cost;
    notified = revoked = tracked = pci_disabled = published = false;
    warnings = loss_calls = remove_calls = detach_calls = 0;

    nv_pci_remove(&pci);
    assert(notified && pci_disabled && pci.drvdata == NULL && !queued_work);
    assert(loss_calls == lost && remove_calls == 1 && detach_calls == lost);
    assert(revoked == lost && tracked == lost && published == lost);
    return warnings == (lost && total > 30 ? 1u : 0u) &&
           jiffies - started_at == total + (lost ? 40 : 0);
}

static bool test_suspended_loss(bool survivor_resumes_first)
{
    struct pci_dev pci = { .error_state = pci_channel_io_perm_failure };
    nv_linux_state_t gpu = { .pci_dev = &pci,
                             .nv = { .gpu_id = 42, .flags = NV_FLAG_INITIALIZED },
                             .usage_count = 1 };
    struct device dev = { .pci = &pci };

    pci.drvdata = &gpu;
    notified = revoked = tracked = pci_disabled = published = lose_on_open_drain = false;
    warnings = loss_calls = remove_calls = detach_calls = 0;
    lost_resume_calls = survivor_resumes = 0;
    assert(suspend_counter == 0);
    assert(nvidia_suspend(&dev, NV_PM_ACTION_STANDBY, true) == NV_OK);
    assert(gpu.modeset_suspend_generation == nv_modeset_callback_generation);
    nvidia_modeset_suspend(43);
    started_at = jiffies;
    worker_elapsed = 0;
    if (survivor_resumes_first)
        nvidia_modeset_resume(43);
    nv_pci_remove(&pci);
    if (!survivor_resumes_first) {
        assert(survivor_resumes == 0);
        nvidia_modeset_resume(43);
    }

    bool ok = suspend_counter == 0 && lost_resume_calls == 1 && survivor_resumes == 1 &&
              gpu.modeset_suspend_generation == 0;
    printf("%s A2 %s first (pending suspends %u, survivor resumes %u)\n",
           ok ? "PASS" : "FAIL", survivor_resumes_first ? "survivor resume" : "removal",
           suspend_counter, survivor_resumes);
    return ok;
}

static void test_suspend_bookkeeping(bool stock)
{
    struct pci_dev pci = { 0 };
    struct device dev = { .pci = &pci };
    nv_linux_state_t gpu = { .pci_dev = &pci,
                             .nv = { .gpu_id = 43, .flags = NV_FLAG_INITIALIZED } };
    NV_STATUS (*suspend_gpu)(struct device *, nv_pm_action_t, NvBool) =
        stock ? stock_nvidia_suspend : nvidia_suspend;
    NV_STATUS (*resume_gpu)(struct device *, nv_pm_action_t) =
        stock ? stock_nvidia_resume : nvidia_resume;
    NvU64 generation = stock ? 0 : nv_modeset_callback_generation;

    pci.drvdata = &gpu;
    suspend_counter = power_calls = survivor_resumes = 0;
    assert(suspend_gpu(&dev, NV_PM_ACTION_STANDBY, true) == NV_OK);
    assert(suspend_gpu(&dev, NV_PM_ACTION_STANDBY, false) == NV_OK);
    assert(power_calls == 1 && suspend_counter == 1 && gpu.suspend_count == 1 &&
           gpu.modeset_suspend_generation == generation);
    assert(resume_gpu(&dev, NV_PM_ACTION_RESUME) == NV_OK);
    assert(power_calls == 1 && suspend_counter == 1 && gpu.suspend_count == 0 &&
           gpu.modeset_suspend_generation == generation);
    power_status = NV_ERR_NOT_SUPPORTED;
    assert(resume_gpu(&dev, NV_PM_ACTION_RESUME) == NV_ERR_NOT_SUPPORTED);
    assert(power_calls == 2 && suspend_counter == 1 &&
           gpu.modeset_suspend_generation == generation && (gpu.nv.flags & NV_FLAG_SUSPENDED));
    power_status = NV_OK;
    assert(resume_gpu(&dev, NV_PM_ACTION_RESUME) == NV_OK);
    assert(power_calls == 3 && suspend_counter == 0 &&
           gpu.modeset_suspend_generation == 0 && !(gpu.nv.flags & NV_FLAG_SUSPENDED));
}

static void test_healthy_resume(void)
{
    test_suspend_bookkeeping(true);
    test_suspend_bookkeeping(false);
    puts("PASS A2 nv.c nested suspend and failed resume retain the notification until successful resume");

    suspend_counter = survivor_resumes = 0;
    stock_nvidia_modeset_suspend(0);
    stock_nvidia_modeset_suspend(43);
    stock_nvidia_modeset_resume(43);
    assert(suspend_counter == 1 && survivor_resumes == 0);
    stock_nvidia_modeset_resume(0);
    assert(suspend_counter == 0 && survivor_resumes == 1);

    survivor_resumes = 0;
    nvidia_modeset_suspend(0);
    nvidia_modeset_suspend(43);
    nvidia_modeset_resume(43);
    assert(suspend_counter == 1 && survivor_resumes == 0);
    nvidia_modeset_resume(0);
    assert(suspend_counter == 0 && survivor_resumes == 1);
    puts("PASS A2 healthy device and global suspend notifications match stock");
}

enum release_at { AFTER_WORKER, BEFORE_WORKER, BEFORE_ADMISSION_CLOSE };

static bool test_remove_with_dma_buf(bool late_loss, enum release_at release_at)
{
    struct pci_dev pci = { .error_state = late_loss ? pci_channel_io_frozen :
                                                    pci_channel_io_perm_failure };
    nv_linux_state_t gpu = { .pci_dev = &pci, .nv = { .gpu_id = 42 }, .usage_count = 1 };
    nv_dma_buf_file_private_t priv = {
        .nv = &gpu.nv, .refs = 2, .num_objects = 1,
        .attached_size = 4096, .export_entry = { .linked = true },
        .fence_pending = release_at != AFTER_WORKER,
    };
    struct dma_buf buf = { .priv = &priv };
    bool revoked_while_open, preserved = true;
    pci.drvdata = &gpu;
    native_export = &priv;
    final_put_before_worker = release_at == BEFORE_WORKER ? &buf : NULL;
    fence_drains = early_fence_drops = 0;
    notified = revoked = tracked = pci_disabled = published = false;
    lose_on_open_drain = late_loss;
    warnings = loss_calls = remove_calls = detach_calls = 0;
    for (int i = 0; i < PHASES; i++)
        costs[i] = 0;
    started_at = jiffies;
    worker_elapsed = 0;

    if (release_at == BEFORE_ADMISSION_CLOSE) {
        assert(pci_dev_is_disconnected(&pci) && !gpu.dma_buf_revoked && !tracked);
        nv_dma_buf_release(&buf);
        preserved = priv.export_entry.linked && priv.refs == 1 && priv.num_objects == 1 &&
                    priv.fence_pending && !buf.priv && !gpu.usage_count;
    }
    nv_pci_remove(&pci);
    final_put_before_worker = NULL;
    revoked_while_open = buf.priv == &priv && priv.refs == 1 && !priv.export_entry.linked;
    if (release_at == AFTER_WORKER)
        nv_dma_buf_release(&buf);
    native_export = NULL;
    if (release_at != AFTER_WORKER) {
        bool ok = preserved && fence_drains == 1 && !early_fence_drops && !priv.refs &&
                  !buf.priv && published && pci_disabled;
        const char *when = release_at == BEFORE_ADMISSION_CLOSE ?
            "after PCI disconnect and before driver admission closes" :
            late_loss ? "before late-loss worker start" : "before initial-loss worker start";
        printf("%s F3 final release %s preserves the export and fence for the worker\n",
               ok ? "PASS" : "FAIL", when);
        return ok;
    }
    if (!revoked_while_open || priv.refs || priv.export_entry.linked || buf.priv ||
        gpu.usage_count || !revoked || !published || !pci_disabled || pci.drvdata) {
        printf("FAIL H3 native DMA-BUF after removal (refs after close: %u, PCI torn down: %d)\n",
               priv.refs, pci_disabled);
        return false;
    }
    printf("PASS H3 %s loss revokes and tears down with a native DMA-BUF fd open\n",
           late_loss ? "late" : "initial");
    return true;
}

static bool test_stock_control(bool stock, bool gsp, bool tbt, unsigned int usage, bool enabled)
{
    struct pci_dev pci = { .error_state = pci_channel_io_normal };
    nv_linux_state_t gpu = { .pci_dev = &pci,
                             .nv = { .gpu_id = 42, .flags = NV_FLAG_INITIALIZED,
                                     .thunderbolt_attached = tbt },
                             .usage_count = usage };
    OBJGPU rm_gpu = { .nv = &gpu.nv, .gsp = gsp, .setProperty = set_property };
    nv_dma_buf_file_private_t priv = {
        .nv = &gpu.nv, .refs = usage, .export_entry = { .linked = usage != 0 },
    };
    struct device dev = { .pci = &pci };
    bool expect_wait = !gsp && usage != 0;

    pci.drvdata = &gpu;
    notified = revoked = tracked = pci_disabled = published = lose_on_open_drain = false;
    warnings = loss_calls = remove_calls = detach_calls = waits = 0;
    memset(costs, 0, sizeof(costs));
    native_export = usage ? &priv : NULL;
    NVreg_EnableSurpriseRemoval = enabled;
    (stock ? stock_classify : RmCheckForExternalGpu)(&rm_gpu, NULL);
    suspend_counter = lost_resume_calls = 0;
    assert((stock ? stock_nvidia_suspend : nvidia_suspend)(&dev, NV_PM_ACTION_STANDBY,
                                                          true) == NV_OK);
    close_during_delay = &pci;
    if (stock)
        stock_nv_pci_remove_helper(&pci, true);
    else
        nv_pci_remove(&pci);
    NVreg_EnableSurpriseRemoval = true;
    close_during_delay = NULL;
    native_export = NULL;

    bool reported = gsp || tbt;
    bool ok = notified && !pci.drvdata && remove_calls == 1 &&
              pci_disabled == (expect_wait || usage == 0) &&
              !loss_calls && !detach_calls && !lost_resume_calls && suspend_counter == 1 &&
              !revoked && !tracked && !(gpu.nv.flags & NV_FLAG_IN_SURPRISE_REMOVAL) &&
              !published && waits == expect_wait &&
              gpu.usage_count == (expect_wait ? 0 : usage) &&
              priv.refs == gpu.usage_count && priv.export_entry.linked == (priv.refs != 0) &&
              rm_gpu.external == gsp && rm_gpu.property_writes == (gsp ? 1U : 0U) &&
              gpu.nv.is_external_gpu == gsp &&
              (stock || gpu.nv.external_gpu_status ==
               (reported ? NV_EXTERNAL_GPU_YES : NV_EXTERNAL_GPU_NO));
    if (!ok)
        printf("FAIL F3 %s classification control (GSP: %d, TBT: %d, export: %u, switch: %d, waits: %u)\n",
               stock ? "620.85.02" : "patched", gsp, tbt, usage, enabled, waits);
    suspend_counter = 0;
    return ok;
}

static bool test_reinitialization(bool stock, bool enabled)
{
    struct pci_dev pci = { .error_state = pci_channel_io_normal };
    nv_linux_state_t gpu = { .pci_dev = &pci, .nv = { .gpu_id = 42 },
                             .usage_count = 1 };
    OBJGPU rm_gpu = { .nv = &gpu.nv, .gsp = true, .setProperty = set_property };

    pci.drvdata = &gpu;
    notified = revoked = tracked = pci_disabled = published = lose_on_open_drain = false;
    warnings = loss_calls = remove_calls = detach_calls = waits = 0;
    memset(costs, 0, sizeof(costs));
    NVreg_EnableSurpriseRemoval = enabled;
    (stock ? stock_classify : RmCheckForExternalGpu)(&rm_gpu, NULL);
    bool ok = rm_gpu.external && gpu.nv.is_external_gpu && rm_gpu.property_writes == 1;

    /* A negative verdict without teardown preserves both positive values. */
    rm_gpu.gsp = false;
    (stock ? stock_classify : RmCheckForExternalGpu)(&rm_gpu, NULL);
    ok = ok && rm_gpu.external && gpu.nv.is_external_gpu && rm_gpu.property_writes == 1;

    /* Same PCI binding after RM teardown; the next bridge query is negative. */
    rm_gpu.external = false;
    (stock ? stock_classify : RmCheckForExternalGpu)(&rm_gpu, NULL);
    ok = ok && !rm_gpu.external && gpu.nv.is_external_gpu && rm_gpu.property_writes == 1 &&
         (stock || gpu.nv.external_gpu_status == NV_EXTERNAL_GPU_NO);

    /* Let an incorrect usage wait finish so the regression reports a failure. */
    close_during_delay = &pci;
    if (stock)
        stock_nv_pci_remove_helper(&pci, true);
    else
        nv_pci_remove(&pci);
    close_during_delay = NULL;
    NVreg_EnableSurpriseRemoval = true;

    ok = ok && !waits && gpu.usage_count == 1 && !rm_gpu.external &&
         gpu.nv.is_external_gpu && notified && !pci.drvdata && remove_calls == 1 &&
         !tracked && !revoked && !published && !pci_disabled &&
         !loss_calls && !detach_calls && !(gpu.nv.flags & NV_FLAG_IN_SURPRISE_REMOVAL);
    printf("%s F3 %s positive-then-negative re-init (switch: %d): stock set-on-positive fields, stock usage-wait bypass (waits: %u)\n",
           ok ? "PASS" : "FAIL", stock ? "620.85.02" : "patched", enabled, waits);
    return ok;
}

static bool test_gsp_negative_stock_wait(void)
{
    struct pci_dev pci = { .error_state = pci_channel_io_normal };
    nv_linux_state_t gpu = { .pci_dev = &pci,
                             .nv = { .gpu_id = 42, .thunderbolt_attached = true },
                             .usage_count = 1 };
    OBJGPU rm_gpu = { .nv = &gpu.nv, .gsp = false, .setProperty = set_property };
    nv_dma_buf_file_private_t priv = {
        /* The live native export owns both the fd and export-list references. */
        .nv = &gpu.nv, .refs = 2, .export_entry = { .linked = true },
    };

    pci.drvdata = &gpu;
    notified = revoked = tracked = pci_disabled = published = lose_on_open_drain = false;
    warnings = loss_calls = remove_calls = detach_calls = waits = 0;
    memset(costs, 0, sizeof(costs));
    NVreg_EnableSurpriseRemoval = true;
    native_export = &priv;
    close_during_delay = &pci;
    RmCheckForExternalGpu(&rm_gpu, NULL);
    nv_pci_remove(&pci);
    close_during_delay = NULL;
    native_export = NULL;

    bool ok = !rm_gpu.external && !rm_gpu.property_writes &&
              gpu.nv.external_gpu_status == NV_EXTERNAL_GPU_YES &&
              !gpu.nv.is_external_gpu && waits == 1 && !tracked && !revoked &&
              !gpu.dma_buf_revoked && !published &&
              !gpu.usage_count && !priv.refs && !priv.export_entry.linked &&
              notified && pci_disabled && !pci.drvdata &&
              pci.error_state == pci_channel_io_normal && !loss_calls && !detach_calls;
    printf("%s F3 switch-ON GSP-negative connected native export (Thunderbolt): stock usage wait, no tracking or revoke (waits: %u, tracked: %d, revoked: %d)\n",
           ok ? "PASS" : "FAIL",
           waits, tracked, revoked);
    return ok;
}

static bool test_saturated_notifiers(void)
{
    queue_stalled_importers = true;
    assert(test_removal(pci_channel_io_perm_failure, REVOKE, 30, 0));
    queue_stalled_importers = false;
    assert(revoke_queue.blocked + notify_queue.blocked == NODE_ACTIVE_LIMIT);
    bool ok = test_removal(pci_channel_io_perm_failure, REVOKE, 1, 0) && !flush_blocked;
    printf("%s F3 later PCI revoke runs with a node's notifier slots occupied\n",
           ok ? "PASS" : "FAIL");
    revoke_queue.active = revoke_queue.blocked = 0;
    notify_queue.active = notify_queue.blocked = 0;
    return ok;
}

static bool test_orderly_remove_with_vma(bool unbind)
{
    struct pci_dev pci = { .error_state = pci_channel_io_normal, .refs = 1 };
    nv_linux_state_t gpu = { .pci_dev = &pci, .nv = { .gpu_id = 42, .is_external_gpu = true } };
    nv_dma_buf_file_private_t priv = {
        .nv = &gpu.nv, .refs = 2, .num_objects = 1, .attached_size = 4096,
        .handles = { { .phys_refcount = 1 } }, .export_entry = { .linked = true },
    };
    struct nv_dma_buf_cpu_mapping mapping = {
        .priv = &priv, .refs = 1, .mm = &mapping, .entry = { .linked = true },
    };
    struct vm_area_struct surviving = { .mapping = &mapping }, closing = surviving;

    pci.drvdata = live_gpu = &gpu;
    notified = revoked = tracked = pci_disabled = published = lose_on_open_drain = false;
    warnings = loss_calls = remove_calls = detach_calls = 0;
    memset(costs, 0, sizeof(costs));
    stale_pci_reads = 0;

    assert(nv_dma_buf_dev_get(&gpu.nv, NULL) == 0);
    nv_dma_buf_vma_open(&closing);
    assert(mapping.refs == 2 && priv.handles[0].phys_refcount == 2);
    nv_pci_remove(&pci);
    live_gpu = NULL;
    assert(!pci.drvdata && pci.error_state == pci_channel_io_normal && gpu.usage_count == 1);
    if (unbind)
        pci.error_state = pci_channel_io_perm_failure; /* Later loss of the unbound device. */
    else
        pci.released = --pci.refs == 0; /* PCI core drops its reference on powered removal. */

    nv_dma_buf_vma_release(&closing);
    bool ok = !stale_pci_reads && !gpu.dma_buf_revoked && !tracked && !queued_work &&
              priv.export_entry.linked && mapping.entry.linked && mapping.refs == 1 &&
              priv.handles[0].phys_refcount == 1;
    printf("%s F3 late native VMA close after %s (stale PCI reads %u, physical refs %u)\n",
           ok ? "PASS" : "FAIL", unbind ? "orderly unbind and later PCI loss" : "powered eGPU removal",
           stale_pci_reads, priv.handles[0].phys_refcount);
    return ok;
}

static bool test_disabled_removal(bool late_loss)
{
    struct pci_dev pci = { .error_state = late_loss ? pci_channel_io_frozen :
                                                    pci_channel_io_perm_failure };
    nv_linux_state_t gpu = { .pci_dev = &pci,
                             .nv = { .gpu_id = 42, .is_external_gpu = true }, .usage_count = 1 };

    pci.drvdata = &gpu;
    NVreg_EnableSurpriseRemoval = false;
    nv_pci_revoke_wq = NULL;
    bool reported_lost = nv_pci_dev_is_lost(&pci);

    notified = revoked = tracked = pci_disabled = published = false;
    lose_on_open_drain = late_loss;
    warnings = loss_calls = remove_calls = detach_calls = 0;
    started_at = jiffies;
    worker_elapsed = 0;
    nv_pci_remove(&pci);

    bool ok = !reported_lost && pci_dev_is_disconnected(&pci) && !nv_pci_dev_is_lost(&pci) &&
              notified && !pci_disabled && !pci.drvdata && !queued_work &&
              remove_calls == 1 && !loss_calls && !detach_calls && !gpu.nv.flags &&
              !gpu.dma_buf_revoked && !revoked && !tracked && !published;
    printf("%s H5 disabled handling takes orderly removal with %s PCI disconnect\n",
           ok ? "PASS" : "FAIL", late_loss ? "late" : "initial");
    NVreg_EnableSurpriseRemoval = true;
    nv_pci_revoke_wq = &revoke_queue;
    return ok;
}

static bool test_removal_warn_unlocks(void)
{
    struct pci_dev pci = { .error_state = pci_channel_io_normal };
    nv_linux_state_t gpu = { .pci_dev = &pci,
                             .nv.gpu_id = 42, .usage_count = 1 };

    pci.drvdata = &gpu;
    forget_during_delay = &pci;
    notified = revoked = tracked = pci_disabled = published = lose_on_open_drain = false;
    remove_calls = removal_warns = 0;
    nv_pci_remove(&pci);
    forget_during_delay = NULL;

    bool ok = removal_warns == 1 && !devices_lock && !gpu.ldata_lock;
    printf("%s H6 removal WARN releases the devices lock\n", ok ? "PASS" : "FAIL");
    return ok;
}

static bool test_registration(bool stock, bool enabled, unsigned int fail_alloc, int pci_error)
{
    NVreg_EnableSurpriseRemoval = enabled;
    nv_pci_revoke_wq = nv_pci_notify_wq = NULL;
    revoke_queue.allocated = notify_queue.allocated = false;
    fail_queue_alloc = fail_alloc;
    registration_error = pci_error;
    queue_allocs = queue_destroys = registrations = unregistrations = probe_waits = 0;

    const int rc = stock ? stock_nv_pci_register_driver() : nv_pci_register_driver();
    if (rc == 0) {
        if (stock)
            stock_nv_pci_unregister_driver();
        else
            nv_pci_unregister_driver();
    }

    const bool queue_oom = enabled && fail_alloc != 0;
    const bool registered = !queue_oom && pci_error == 0;
    const unsigned int expected_allocs = enabled ? (queue_oom ? fail_alloc : 2) : 0;
    const bool ok = rc == (queue_oom ? -ENOMEM : pci_error) &&
                    queue_allocs == expected_allocs && queue_destroys == expected_allocs - queue_oom &&
                    registrations == !queue_oom && unregistrations == registered &&
                    probe_waits == registered && !nv_pci_driver_registration_in_progress &&
                    !revoke_queue.allocated && !notify_queue.allocated;
    printf("%s H6 %s PCI registration (switch %d, failing allocation %u, PCI error %d) returned %d with %u allocations and %u destroys\n",
           ok ? "PASS" : "FAIL", stock ? "stock" : "patched", enabled, fail_alloc, pci_error,
           rc, queue_allocs, queue_destroys);

    NVreg_EnableSurpriseRemoval = true;
    nv_pci_revoke_wq = &revoke_queue;
    nv_pci_notify_wq = &notify_queue;
    revoke_queue.allocated = notify_queue.allocated = true;
    return ok;
}

int main(void)
{
    test_generation();
    puts("PASS G2-B1 delayed detach only reaches the registration that received removal");

    assert(test_removal(pci_channel_io_frozen, OPEN_QUEUE, 0, 0));
    puts("PASS T1 frozen PCI channel follows stock removal");

    assert(test_removal(pci_channel_io_perm_failure, REVOKE, 1, 0));
    for (int phase = OPEN_QUEUE; phase < PHASES; phase++)
        assert(test_removal(pci_channel_io_perm_failure, phase, 45, 0));
    assert(test_removal(pci_channel_io_frozen, REVOKE, 20, 15));
    assert(test_removal(pci_channel_io_frozen, REVOKE, 1, 35));
    puts("PASS G2-B2 open drain, modeset, device locks and revoke share the deadline from PCI remove entry");
    puts("PASS H1 timed-out work finishes before PCI teardown or detach with an fd still open");
    bool ok = test_disabled_removal(false);
    ok = test_disabled_removal(true) && ok;
    test_healthy_resume();
    ok = test_suspended_loss(false) && ok;
    ok = test_suspended_loss(true) && ok;
    ok = test_removal_warn_unlocks() && ok;
    ok = test_registration(true, false, 1, 0) && ok;
    ok = test_registration(false, false, 1, 0) && ok;
    ok = test_registration(true, false, 0, -ENODEV) && ok;
    ok = test_registration(false, false, 0, -ENODEV) && ok;
    ok = test_registration(false, true, 1, 0) && ok;
    ok = test_registration(false, true, 2, 0) && ok;
    ok = test_registration(false, true, 0, -ENODEV) && ok;
    ok = test_registration(false, true, 0, 0) && ok;
    ok = test_remove_with_dma_buf(false, AFTER_WORKER) && ok;
    ok = test_remove_with_dma_buf(true, AFTER_WORKER) && ok;
    ok = test_remove_with_dma_buf(false, BEFORE_WORKER) && ok;
    ok = test_remove_with_dma_buf(true, BEFORE_WORKER) && ok;
    ok = test_remove_with_dma_buf(false, BEFORE_ADMISSION_CLOSE) && ok;
    ok = test_orderly_remove_with_vma(false) && ok;
    ok = test_orderly_remove_with_vma(true) && ok;
    ok = test_saturated_notifiers() && ok;
    for (int stock = 0; stock <= 1; stock++) {
        for (int enabled = 0; enabled <= 1; enabled++) {
            ok = test_reinitialization(stock, enabled) && ok;
            for (int gsp = 0; gsp <= 1; gsp++)
                for (int tbt = 0; tbt <= 1; tbt++)
                    for (unsigned int usage = 0; usage <= 1; usage++)
                        ok = test_stock_control(stock, gsp, tbt, usage, enabled) && ok;
        }
    }
    if (ok)
        puts("PASS F3 32 stock-policy classification controls preserve usage waits and suspend accounting");
    ok = test_gsp_negative_stock_wait() && ok;
    return !ok;
}
