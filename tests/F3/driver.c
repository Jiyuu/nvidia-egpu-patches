/* SPDX-License-Identifier: MIT */

#include "nv-removal-policy.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define NV_OK 0
#define NV_API_CALL
#define NV_FALSE false
#define NV_DMABUF_EXPORT_MAPPING_TYPE_DEFAULT 0
#define NV_DMABUF_EXPORT_MAPPING_TYPE_FORCE_PCIE 1
#define NV_FLAG_INITIALIZED 0x1
#define NV_FLAG_IN_SURPRISE_REMOVAL 0x8000
#define GPU_UUID_LEN STOCK_GPU_UUID_LEN

#define LOCK_NV_LINUX_DEVICES() ((void)0)
#define UNLOCK_NV_LINUX_DEVICES() ((void)0)
#define NV_STATE_PTR(nvl) (&(nvl)->nv)
#define NV_GET_NVL_FROM_NV_STATE(nv) ((nv_linux_state_t *)((char *)(nv) - offsetof(nv_linux_state_t, nv)))
#define WARN_ON(condition) test_warn_on(!!(condition))
#define READ_ONCE(value) (value)
#define WRITE_ONCE(field, value) ((field) = (value))

static bool test_warn_on(bool condition) { return condition; }

typedef bool NvBool;
typedef uint32_t NvU32;
typedef uint8_t NvU8;
typedef int nvidia_stack_t;

typedef struct {
    NvU32 gpu_id;
    NvU32 flags;
    bool is_external_gpu;
} nv_state_t;

struct list_head { struct list_head *next, *prev; };
#define LIST_HEAD(name) struct list_head name = { &name, &name }

static void init_list(struct list_head *head) { head->next = head->prev = head; }
static inline bool list_empty(const struct list_head *head) { return head->next == head; }
static void list_add(struct list_head *entry, struct list_head *head)
{
    entry->next = head->next;
    entry->prev = head;
    head->next->prev = entry;
    head->next = entry;
}
static void list_del(struct list_head *entry)
{
    entry->next->prev = entry->prev;
    entry->prev->next = entry->next;
}
static void list_splice_init(struct list_head *from, struct list_head *to)
{
    if (from->next != from)
    {
        to->next = from->next;
        to->prev = from->prev;
        to->next->prev = to;
        to->prev->next = to;
        init_list(from);
    }
}

#define list_entry(ptr, member) \
    ((ptr) == head ? NULL : (nv_dma_buf_file_private_t *) \
        ((char *)(ptr) - offsetof(nv_dma_buf_file_private_t, member)))
#define list_for_each_entry_safe(pos, next_entry, list, member) \
    for (struct list_head *head = (list); head != NULL; head = NULL) \
        for ((pos) = list_entry(head->next, member); \
             (pos) != NULL && (((next_entry) = list_entry((pos)->member.next, member)), true); \
             (pos) = (next_entry))
#define list_for_each_entry(pos, list, member) \
    for (struct list_head *head = (list); head != NULL; head = NULL) \
        for ((pos) = list_entry(head->next, member); (pos) != NULL; \
             (pos) = list_entry((pos)->member.next, member))

typedef struct state {
    struct state *next;
    struct pci_dev *pci_dev;
    nv_state_t nv;
    bool pci_probe_deferred;
    bool pci_removal_pending;
    bool pci_removal_complete;
    bool dma_buf_revoked;
    bool dma_buf_orderly_detached;
    int dma_buf_rm_lock, dma_buf_exports_lock;
    struct list_head dma_buf_exports;
    struct nv_removal_key removal_key;
    unsigned int gpu_id_refs, gpu_uuid_refs;
    int usage_count, ldata_lock;
    void *dev;
} nv_linux_state_t;

static nv_linux_state_t gpu;
static nv_linux_state_t replacement;
static nv_linux_state_t *live_gpu = &gpu;
static nv_linux_state_t *nv_linux_removing_devices;
static unsigned int locks, unlocks, rm_calls, device_puts, frees;
static unsigned int ranges_freed, removed_freed;
static unsigned int os_ranges_freed, port_ranges_freed;
static unsigned int shutdowns, shutdown_logs;
static bool shutdown_on_last_close;

static inline void shutdown_warning(void *dev, const char *format, const char *bdf)
{
    assert(dev == gpu.dev && !gpu.usage_count && !(gpu.nv.flags & NV_FLAG_INITIALIZED));
    assert(strstr(format, "%s") && strstr(format, "adapter") && strstr(format, "shut down"));
    assert(strcmp(bdf, "0001:02:03.1") == 0);
    ++shutdown_logs;
}
#define dev_warn_ratelimited shutdown_warning
static unsigned int reprobe_requests;
static int g_resServ;

static int lock_status;

static int serverLockAllClients(int *server) { (void) server; locks++; return lock_status; }
static void serverUnlockAllClients(int *server) { (void) server; unlocks++; }
static void up(int *lock) { (void) lock; }
static void spin_lock(int *lock) { assert(*lock == 0); *lock = 1; }
static void spin_unlock(int *lock) { assert(*lock == 1); *lock = 0; }
static void atomic64_dec(int *v) { --*v; device_puts++; }
static int atomic64_read(const int *v) { return *v; }
static bool down_read_trylock(int *lock)
{
    if (*lock < 0)
        return false;
    ++*lock;
    return true;
}
static void up_read(int *lock) { assert(*lock > 0); --*lock; }
static void down_write(int *lock) { assert(*lock == 0); *lock = -1; }
static void up_write(int *lock) { assert(*lock == -1); *lock = 0; }
static void nv_pci_retry_deferred_probes_locked(void) { reprobe_requests++; }
static void nv_linux_free_removed_gpu(nv_linux_state_t *nvl, nvidia_stack_t *sp)
{
    assert(nvl->pci_removal_complete);
    (void) sp;
    removed_freed++;
}
static const NvU8 *nv_get_cached_uuid(nv_state_t *nv)
{
    return NV_GET_NVL_FROM_NV_STATE(nv)->removal_key.uuid;
}
static nv_linux_state_t *find_gpu_by_key_locked(NvU32 gpu_id, const NvU8 *uuid)
{
    (void) gpu_id;
    (void) uuid;
    return live_gpu;
}
static nv_linux_state_t *find_gpu_id(NvU32 gpu_id) { return find_gpu_by_key_locked(gpu_id, NULL); }
static nv_linux_state_t *find_uuid(const NvU8 *uuid) { return find_gpu_by_key_locked(0, uuid); }
static void nv_close_device(nv_state_t *nv, nvidia_stack_t *sp)
{
    assert(nv == &gpu.nv);
    (void) sp;
    gpu.usage_count--;
    device_puts++;
    if (shutdown_on_last_close && !gpu.usage_count)
    {
        assert(gpu.nv.flags & NV_FLAG_INITIALIZED);
        gpu.nv.flags &= ~NV_FLAG_INITIALIZED; /* nv_stop_device after rm_shutdown_adapter. */
        ++shutdowns;
    }
}
static int rm_set_external_kernel_client_count(nvidia_stack_t *sp, nv_state_t *nv, NvBool inc)
{
    (void) sp;
    assert(nv == &gpu.nv && !inc);
    rm_calls++;
    return NV_OK;
}

typedef struct { void *pRanges; } MemoryArea;

typedef struct {
    unsigned int phys_refcount;
    MemoryArea memArea;
    NvBool owns_ranges;
    void (*free_ranges)(void *);
    void *mem_info;
} nv_dma_buf_mem_handle_t;

typedef struct {
    nv_state_t *nv;
    bool static_phys_addrs;
    unsigned int num_objects, total_objects, attached_size;
    unsigned int refs;
    struct list_head export_entry;
    struct dma_buf *dmabuf;
    int lock;
    nv_dma_buf_mem_handle_t handles[2];
    NvU8 mapping_type;
    int h_client, h_device, h_subdevice;
    void *mig_info;
} nv_dma_buf_file_private_t;

struct dma_buf { nv_dma_buf_file_private_t *priv; };

static int nv_kmem_cache_alloc_stack(nvidia_stack_t **sp) { *sp = NULL; return 0; }
static void nv_kmem_cache_free_stack(nvidia_stack_t *sp) { (void) sp; }
static void nv_dma_buf_put_phys_addresses(nv_dma_buf_file_private_t *priv, NvU32 i, NvU32 n)
{
    (void) i;
    (void) n;
    rm_calls++;
    priv->handles[0].phys_refcount = 0;
}
static void nv_dma_buf_undup_mem_handles(nvidia_stack_t *sp, NvU32 i, NvU32 n,
                                       nv_dma_buf_file_private_t *priv)
{
    (void) sp;
    (void) i;
    (void) n;
    rm_calls++;
    priv->num_objects = 0;
    priv->attached_size = 0;
}
static void rm_dma_buf_put_client_and_device(nvidia_stack_t *sp, nv_state_t *nv,
                                            int client, int device, int subdevice, void *mig)
{
    (void) sp;
    (void) nv;
    (void) client;
    (void) device;
    (void) subdevice;
    (void) mig;
    rm_calls++;
}
static void nv_dma_buf_free_file_private(nv_dma_buf_file_private_t *priv) { (void) priv; frees++; }
static void nv_dma_buf_put_file_private(nv_dma_buf_file_private_t *priv)
{
    assert(priv->refs > 0);
    if (--priv->refs == 0)
        frees++;
}
/* This fixture keeps the export fd open without creating a VMA. */
/* Older source refs call the stub without a deadline argument. */
#define nv_dma_buf_revoke_cpu_mappings(...) check_cpu_revoke(__VA_ARGS__, 30)
static void check_cpu_revoke(nv_dma_buf_file_private_t *priv, unsigned long deadline, ...)
{
    assert(deadline == 30 && priv->refs > 0 && priv->nv == &gpu.nv);
    assert(gpu.dma_buf_rm_lock == 0);
}
struct workqueue_struct;
static void nv_dma_buf_prepare_revoke(nv_dma_buf_file_private_t *priv, unsigned long deadline,
                                      struct workqueue_struct *notify_wq)
{
    /* This fixture has no attached importer. */
    assert(deadline == 30 && notify_wq == NULL);
    assert(priv->refs > 0 && priv->nv == &gpu.nv);
}
static void nv_dma_buf_wait_importers(nv_linux_state_t *nvl, struct list_head *exports,
                                     unsigned long deadline)
{
    assert(nvl == &gpu && exports != NULL && deadline == 30);
}
static void mutex_lock(int *lock) { assert(!*lock); *lock = 1; }
static void mutex_unlock(int *lock) { assert(*lock); *lock = 0; }
static void nvidia_dev_put(NvU32 id, nvidia_stack_t *sp, NvBool reset_aware)
{
    assert(id == gpu.nv.gpu_id && !reset_aware);
    (void) sp;
    device_puts++;
}

static int ranges[2], share;

enum { ADDR_SYSMEM, ADDR_FBMEM, PDB_PROP_GPU_COHERENT_CPU_MAPPING };
typedef struct { int address_space; } MEMORY_DESCRIPTOR;
typedef struct gpu {
    bool (*getProperty)(struct gpu *, int);
    bool coherent;
} OBJGPU;

static bool get_property(OBJGPU *obj, int property)
{
    assert(gpu.nv.flags & NV_FLAG_INITIALIZED);
    assert(property == PDB_PROP_GPU_COHERENT_CPU_MAPPING);
    return obj->coherent;
}
static OBJGPU rm_gpu = { .getProperty = get_property };
#define NV_GET_NV_PRIV_PGPU(nv) ((void)(nv), &rm_gpu)
static int memdescGetAddressSpace(MEMORY_DESCRIPTOR *desc)
{
    assert(gpu.nv.flags & NV_FLAG_INITIALIZED);
    return desc->address_space;
}

static void os_free_mem(void *ptr)
{
    assert(ptr == &ranges[0] && os_ranges_freed == 0);
    ++os_ranges_freed;
    ++ranges_freed;
}

static void portMemFree(void *ptr)
{
    assert(ptr == &ranges[1] && port_ranges_freed == 0);
    ++port_ranges_freed;
    ++ranges_freed;
}

static void rm_dma_buf_unmap_mem_handle(nvidia_stack_t *sp, nv_state_t *nv,
                                       int client, int handle, NvU8 type, void *info,
                                       NvBool is_static, MemoryArea area)
{
    (void) sp;
    (void) client;
    (void) type;
    (void) info;
    (void) is_static;
    assert(nv->flags & NV_FLAG_IN_SURPRISE_REMOVAL);
    assert(handle == 0 && area.pRanges == &ranges[ranges_freed]);
    ranges_freed++;
    rm_calls++;
}

struct pci_dev {
    uint16_t domain, vendor, device, subsystem_vendor, subsystem_device;
    uint8_t bus, devfn;
    uint64_t dsn;
    bool disconnected;
    unsigned int refs;
    const char *name;
};

static inline const char *pci_name(const struct pci_dev *pci_dev) { return pci_dev->name; }

static bool NVreg_EnableSurpriseRemoval = true;
static bool pci_dev_is_disconnected(const struct pci_dev *pci_dev) { return pci_dev->disconnected; }
static inline void pci_dev_put(struct pci_dev *pci_dev)
{
    if (pci_dev != NULL)
    {
        assert(pci_dev->refs);
        pci_dev->refs--;
    }
}

#define NV_PCI_DOMAIN_NUMBER(pdev) ((pdev)->domain)
#define NV_PCI_BUS_NUMBER(pdev) ((pdev)->bus)
#define NV_PCI_SLOT_NUMBER(pdev) ((pdev)->devfn >> 3)
#define PCI_FUNC(devfn) ((devfn) & 7)
#if NV_IS_EXPORT_SYMBOL_PRESENT_pci_get_dsn
static uint64_t pci_get_dsn(struct pci_dev *pci_dev) { return pci_dev->dsn; }
#endif

#include "driver.inc"

static bool check_range_allocators(void)
{
    for (int space = ADDR_SYSMEM; space <= ADDR_FBMEM; ++space)
        for (int coherent = 0; coherent <= 1; ++coherent)
            for (NvU8 type = NV_DMABUF_EXPORT_MAPPING_TYPE_DEFAULT;
                 type <= NV_DMABUF_EXPORT_MAPPING_TYPE_FORCE_PCIE; ++type)
            {
                MEMORY_DESCRIPTOR desc = { .address_space = space };
                void (*release)(void *) = NULL;
                bool os_alloc = space == ADDR_SYSMEM ||
                                (coherent && type == NV_DMABUF_EXPORT_MAPPING_TYPE_DEFAULT);

                gpu.nv.flags = NV_FLAG_INITIALIZED;
                rm_gpu.coherent = coherent;
                rm_dma_buf_get_range_free(&gpu.nv, type, &desc, &release);
                gpu.nv.flags = 0;
                os_ranges_freed = port_ranges_freed = ranges_freed = 0;
                release(&ranges[os_alloc ? 0 : 1]);
                if (ranges_freed != 1 || os_ranges_freed != (unsigned int)os_alloc ||
                    port_ranges_freed != (unsigned int)!os_alloc)
                    return false;
            }
    return true;
}

static bool check_locks(void (*stock)(nv_state_t *), void (*current)(nv_state_t *))
{
    for (unsigned int external = 0; external <= 1; external++)
    {
        unsigned int stock_locks, stock_unlocks;
        gpu.nv.is_external_gpu = external;
        gpu.nv.flags = 0;
        locks = unlocks = 0;
        stock(&gpu.nv);
        stock_locks = locks;
        stock_unlocks = unlocks;
        locks = unlocks = 0;
        current(&gpu.nv);
        if (locks != stock_locks || unlocks != stock_unlocks)
            return false;
    }
    gpu.nv.is_external_gpu = false;
    gpu.nv.flags = NV_FLAG_IN_SURPRISE_REMOVAL;
    locks = unlocks = 0;
    current(&gpu.nv);
    if (locks != 1 || unlocks != 1)
        return false;

    lock_status = 1;
    locks = unlocks = 0;
    current(&gpu.nv);
    lock_status = NV_OK;
    return locks == 1 && unlocks == 0;
}

static bool check_put(void)
{
    for (unsigned int by_uuid = 0; by_uuid <= 1; by_uuid++)
    {
        const NvU8 *uuid = by_uuid ? gpu.removal_key.uuid : NULL;
        unsigned int *refs = by_uuid ? &gpu.gpu_uuid_refs : &gpu.gpu_id_refs;
        unsigned int stock_calls, stock_puts;
        int stock_usage;

        gpu.usage_count = 2;
        rm_calls = device_puts = 0;
        if (by_uuid)
            stock_nvidia_dev_put_uuid(uuid, NULL);
        else
            stock_nvidia_dev_put(gpu.nv.gpu_id, NULL, false);
        stock_usage = gpu.usage_count;
        stock_calls = rm_calls;
        stock_puts = device_puts;

        gpu.usage_count = 2;
        *refs = 1;
        rm_calls = device_puts = 0;
        nv_put_gpu_by_key(gpu.nv.gpu_id, uuid, NULL, false);
        if (gpu.usage_count != stock_usage || *refs != 0 || rm_calls != stock_calls ||
            device_puts != stock_puts)
            return false;

        nv_put_gpu_by_key(gpu.nv.gpu_id, uuid, NULL, false);
        if (gpu.usage_count != stock_usage || *refs != 0 || rm_calls != stock_calls ||
            device_puts != stock_puts)
            return false;
    }
    return true;
}

static bool check_release(void)
{
    for (unsigned int scenario = 0; scenario <= 3; scenario++)
    {
        bool lost = scenario == 1 || scenario == 2;
        struct pci_dev pci_dev = { .disconnected = scenario != 0, .refs = 2 };
        nv_dma_buf_file_private_t priv = {
            .nv = &gpu.nv, .static_phys_addrs = true, .num_objects = 1, .total_objects = 2,
            .attached_size = 4096, .mig_info = &share, .refs = 2,
            .handles = {
                { .phys_refcount = 1, .memArea = { &ranges[0] }, .owns_ranges = true },
                { .phys_refcount = 1, .memArea = { &ranges[1] }, .owns_ranges = true },
            },
        };
        struct dma_buf buf = { .priv = &priv };
        unsigned int expected_rm_calls = 0;

        gpu.usage_count = 1;
        gpu.pci_dev = &pci_dev;
        NVreg_EnableSurpriseRemoval = scenario != 3;
        gpu.nv.flags = NV_FLAG_INITIALIZED | (lost ? NV_FLAG_IN_SURPRISE_REMOVAL : 0);
        replacement.usage_count = 1;
        replacement.nv.gpu_id = gpu.nv.gpu_id;
        gpu.pci_removal_pending = lost;
        gpu.pci_removal_complete = lost;
        nv_linux_removing_devices = lost ? &gpu : NULL;
        gpu.dma_buf_revoked = false;
        init_list(&gpu.dma_buf_exports);
        list_add(&priv.export_entry, &gpu.dma_buf_exports);
        live_gpu = lost ? &replacement : &gpu;

        ranges_freed = 0;
        if (scenario == 1)
        {
            rm_calls = 0;
            gpu.dma_buf_revoked = true;
            nv_dma_buf_revoke(&gpu, NULL, 30, NULL);
            if (rm_calls != 3 || ranges_freed != 2 || priv.refs != 1)
                return false;
        }
        if (scenario == 2)
            down_write(&gpu.dma_buf_rm_lock);
        if (!lost)
        {
            nv_dma_buf_file_private_t stock_priv = priv;
            struct dma_buf stock_buf = { .priv = &stock_priv };
            rm_calls = device_puts = frees = 0;
            stock_nv_dma_buf_release(&stock_buf);
            expected_rm_calls = rm_calls + 1; /* stock device put includes the client count */
        }
        rm_calls = device_puts = frees = removed_freed = 0;
        nv_dma_buf_release(&buf);
        if (rm_calls != expected_rm_calls || device_puts != 1 || buf.priv != NULL)
            return false;
        if (gpu.usage_count != 0 || replacement.usage_count != 1 ||
            removed_freed != lost || pci_dev.refs != 1)
            return false;

        if (scenario == 2)
        {
            if (frees != 0 || priv.refs != 1)
                return false;
            up_write(&gpu.dma_buf_rm_lock);
            nv_dma_buf_revoke(&gpu, NULL, 30, NULL);
            if (rm_calls != 3 || ranges_freed != 2)
                return false;
        }
        if (frees != 1 || priv.refs != 0)
            return false;
    }
    NVreg_EnableSurpriseRemoval = true;
    gpu.pci_dev = NULL;
    return true;
}

static bool check_probe(void)
{
    struct pci_dev pci_dev = {
        .domain = 1, .bus = 2, .devfn = 25, .dsn = 1234,
        .vendor = 0x10de, .device = 42, .subsystem_vendor = 0x10de, .subsystem_device = 84,
    };
    struct nv_removal_key probe = nv_pci_removal_key(&pci_dev);
    static nv_linux_state_t retired;

    retired = (nv_linux_state_t) {
        .pci_removal_pending = true,
        .gpu_uuid_refs = 1, .usage_count = 1,
        .removal_key = probe,
    };

    nv_linux_removing_devices = &retired;
    retired.removal_key.uuid_known = true;
    retired.removal_key.uuid[0] = 1;
    if (probe.pci_domain != 1 || probe.pci_bus != 2 || probe.pci_device != 3 ||
        probe.pci_function != 1 ||
        probe.pci_dsn != (NV_IS_EXPORT_SYMBOL_PRESENT_pci_get_dsn ? pci_dev.dsn : 0) ||
        !nv_linux_defer_gpu_probe_locked(&probe))
        return false;

    retired.pci_probe_deferred = false;
    pci_dev.bus++;
    pci_dev.dsn++;
    probe = nv_pci_removal_key(&pci_dev);
    if (nv_linux_defer_gpu_probe_locked(&probe) || retired.pci_probe_deferred)
        return false;
    pci_dev.dsn = 0;
    probe = nv_pci_removal_key(&pci_dev);
    if (nv_linux_defer_gpu_probe_locked(&probe) || retired.pci_probe_deferred)
        return false;

    probe.uuid_known = true;
    probe.uuid[0] = 1;
    return nv_linux_defer_gpu_probe_locked(&probe) && retired.pci_probe_deferred;
}

static bool check_release_before_tracking(bool pci_marked, bool shutdown)
{
    MEMORY_DESCRIPTOR mem_info[2] = { { ADDR_SYSMEM }, { ADDR_FBMEM } };
    struct pci_dev pci_dev = { .disconnected = true, .refs = 2, .name = "0001:02:03.1" };
    nv_dma_buf_file_private_t priv = {
        .nv = &gpu.nv, .refs = 2, .num_objects = 2, .total_objects = 2,
        .static_phys_addrs = true, .mig_info = &share,
        .handles = {
            { .phys_refcount = 1, .memArea = { &ranges[0] }, .owns_ranges = true,
              .mem_info = &mem_info[0] },
            { .phys_refcount = 1, .memArea = { &ranges[1] }, .owns_ranges = true,
              .mem_info = &mem_info[1] },
        },
    };
    struct dma_buf buf = { .priv = &priv };

    gpu = (nv_linux_state_t) {
        .usage_count = shutdown ? 2 : 1, .pci_dev = &pci_dev,
        .dma_buf_revoked = !pci_marked, .nv.flags = NV_FLAG_INITIALIZED, .dev = &pci_dev,
    };
    rm_gpu.coherent = false;
    for (unsigned int i = 0; i < priv.total_objects; ++i)
        rm_dma_buf_get_range_free(priv.nv, priv.mapping_type, priv.handles[i].mem_info,
                                  &priv.handles[i].free_ranges);
    /* Only the captured callbacks remain usable after adapter shutdown. */
    priv.handles[0].mem_info = priv.handles[1].mem_info = NULL;
    live_gpu = &gpu;
    nv_linux_removing_devices = NULL;
    init_list(&gpu.dma_buf_exports);
    list_add(&priv.export_entry, &gpu.dma_buf_exports);
    rm_calls = device_puts = frees = removed_freed = ranges_freed = 0;
    shutdowns = shutdown_logs = 0;
    os_ranges_freed = port_ranges_freed = 0;
    nv_dma_buf_release(&buf);
    bool ok = gpu.dma_buf_revoked && !rm_calls && device_puts == 1 &&
              gpu.usage_count == (shutdown ? 1 : 0) && !buf.priv &&
              !removed_freed && !frees && priv.refs == 1 && priv.num_objects == 2 &&
              priv.handles[0].phys_refcount == 1 &&
              gpu.dma_buf_exports.next == &priv.export_entry;

    if (shutdown)
    {
        /* Last ordinary close, still before PCI removal tracking, shuts RM down. */
        shutdown_on_last_close = true;
        nv_put_device_locked(&gpu, NULL, false);
        shutdown_on_last_close = false;
        ok &= shutdowns == 1 && !gpu.usage_count &&
              !(gpu.nv.flags & NV_FLAG_INITIALIZED) && !gpu.pci_removal_pending;
        rm_calls = 0;
    }
    /* Removal tracking serializes with the last close before entering revoke. */
    gpu.pci_removal_pending = true;
    gpu.nv.flags |= NV_FLAG_IN_SURPRISE_REMOVAL;
    nv_dma_buf_revoke(&gpu, NULL, 30, NULL);
    ok &= rm_calls == (shutdown ? 0U : 3U) && ranges_freed == 2 &&
          os_ranges_freed == (shutdown ? 1U : 0U) &&
          port_ranges_freed == (shutdown ? 1U : 0U) &&
          shutdown_logs == (shutdown ? 1U : 0U);
    if (shutdown)
    {
        printf("F3 N3 shutdown-before-revoke: RM calls=%u, range frees os=%u port=%u, BDF logs=%u, exports drained=%d\n",
               rm_calls, os_ranges_freed, port_ranges_freed, shutdown_logs,
               gpu.dma_buf_exports.next == &gpu.dma_buf_exports);
        nv_dma_buf_revoke(&gpu, NULL, 30, NULL);
        ok &= !rm_calls && shutdown_logs == 1 && ranges_freed == 2 &&
              os_ranges_freed == 1 && port_ranges_freed == 1;
    }
    gpu.pci_dev = NULL;
    return ok && frees == 1 && priv.refs == 0 && pci_dev.refs == 1 &&
           gpu.dma_buf_exports.next == &gpu.dma_buf_exports;
}

static bool check_probe_retry(void)
{
    struct nv_removal_key moved = { .pci_dsn = 1234, .pci_bus = 3 };
    struct nv_removal_key replacement_key = { .pci_bus = 2 };
    bool pass = true;

    for (unsigned int by_uuid = 0; by_uuid <= 1; by_uuid++)
    {
        const NvU8 *uuid = by_uuid ? gpu.removal_key.uuid : NULL;
        unsigned int *refs = by_uuid ? &gpu.gpu_uuid_refs : &gpu.gpu_id_refs;
        const struct nv_removal_key *probe = by_uuid ? &moved : &replacement_key;

        gpu = (nv_linux_state_t) {
            .pci_removal_pending = true,
            .removal_key = { .pci_dsn = 1234, .pci_bus = 2 },
            .usage_count = 2,
        };
        *refs = 1;
        nv_linux_removing_devices = &gpu;
        reprobe_requests = 0;
        pass &= nv_linux_defer_gpu_probe_locked(probe) && gpu.pci_probe_deferred;
        nv_linux_finish_gpu_removal(&gpu, NULL);
        /* A different device can trigger a retry before this key drains. */
        pass &= reprobe_requests == 1 && nv_linux_defer_gpu_probe_locked(probe);
        nv_put_gpu_by_key(gpu.nv.gpu_id, uuid, NULL, false);
        pass &= reprobe_requests == 2 && !nv_linux_defer_gpu_probe_locked(probe) &&
                gpu.usage_count == 1 && *refs == 0 && nv_linux_removing_devices == &gpu;
    }

    gpu.pci_removal_complete = false;
    reprobe_requests = 0;
    pass &= nv_linux_defer_gpu_probe_locked(&moved);
    nv_linux_finish_gpu_removal(&gpu, NULL);
    pass &= reprobe_requests == 1 && !nv_linux_defer_gpu_probe_locked(&moved);
    return pass;
}

static bool check_probe_during_teardown(void)
{
    struct nv_removal_key moved = { .uuid_known = true, .uuid = { 1 }, .pci_bus = 3 };
    nv_linux_state_t unrelated = { .pci_removal_complete = true, .pci_probe_deferred = true };
    nv_linux_state_t removing = {
        .pci_removal_pending = true,
        .usage_count = 1, .gpu_uuid_refs = 1,
        .removal_key = { .uuid_known = true, .uuid = { 1 }, .pci_bus = 2 },
    };
    bool pass;

    nv_linux_removing_devices = &removing;
    reprobe_requests = 0;
    pass = nv_linux_defer_gpu_probe_locked(&moved) && removing.pci_probe_deferred;
    nv_put_gpu_by_key(0, moved.uuid, NULL, false);
    pass &= removing.usage_count == 0 && removing.gpu_uuid_refs == 0 &&
            reprobe_requests == 0;
    nv_linux_retry_deferred_probe_locked(&unrelated);
    pass &= reprobe_requests == 1 && nv_linux_defer_gpu_probe_locked(&moved);
    nv_linux_finish_gpu_removal(&removing, NULL);
    return pass && reprobe_requests == 2 && !nv_linux_defer_gpu_probe_locked(&moved);
}

static int report(const char *claim, bool pass)
{
    printf("%s %s\n", pass ? "PASS" : "FAIL", claim);
    return !pass;
}

int main(void)
{
    int status = 0;

    status |= report("A4 RmDisableAdapter client lock pairing",
                     check_locks(stock_RmDisableAdapter, current_RmDisableAdapter));
    status |= report("A4 RmShutdownAdapter client lock pairing",
                     check_locks(stock_RmShutdownAdapter, current_RmShutdownAdapter));
    status |= report("F3-2 paired puts match stock and unmatched puts preserve the other owner", check_put());
    status |= report("C11 late release skips destroyed RM state", check_release());
    status |= report("F3 range callbacks preserve system/coherent versus BAR1 allocators after shutdown",
                     check_range_allocators());
    status |= report("F3 final release before tracking skips ordinary device RM cleanup",
                     check_release_before_tracking(false, false));
    status |= report("F3 final release after PCI disconnect skips ordinary device RM cleanup",
                     check_release_before_tracking(true, false));
    status |= report("F3 N3 denied release then adapter shutdown skips RM, logs the BDF once and finishes",
                     check_release_before_tracking(true, true));
    status |= report("A2a+C10 unknown UUID on unrelated PCI device permits probe", check_probe());
    status |= report("N1/N2 removal completion and keyed puts retry with a plain fd open", check_probe_retry());
    status |= report("F3-3 other-port reprobe waits for RM teardown at zero refs", check_probe_during_teardown());
    return status;
}
