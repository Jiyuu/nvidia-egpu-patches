/* Exercise the driver's mmap and revoke code with a model of the MM and RM interfaces. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned int NvU32, NvHandle, NV_STATUS, refcount_t, vm_fault_t;
typedef uint64_t NvU64;
typedef uint8_t NvU8;
typedef bool NvBool;
typedef int nvidia_stack_t, nv_memory_type_t;

#define NV_OK 0
#define NV_FLAG_INITIALIZED 0x1
#define NV_STATE_PTR(nvl) (nvl)
#define NV_TRUE true
#define NV_MEMORY_TYPE_SYSTEM 1
#define NV_MEMORY_TYPE_FRAMEBUFFER 2
#define NV_DMABUF_EXPORT_MAPPING_TYPE_FORCE_PCIE 1
#define NV_DMA_BUF_ATTACHMENT_HAS_PEER2PEER
#define NV_DBG_ERRORS 0
#define NV_DBG_WARNINGS 0
#define ENOTSUPP 524
#define PAGE_SIZE 4096
#define PAGE_SHIFT 12
#define VM_SHARED (1U << 0)
#define VM_DONTEXPAND (1U << 1)
#define VM_DONTDUMP (1U << 2)
#define VM_DONTCOPY (1U << 3)
#define VM_WRITE (1U << 4)
#define VM_MAYWRITE (1U << 5)
#define VM_PFNMAP (1U << 6)
#define VM_IO (1U << 7)
#define VM_FAULT_SIGBUS 2
#define NV_VMA_SIZE(vma) ((vma)->vm_end - (vma)->vm_start)
#define NV_VMA_OFFSET(vma) ((vma)->vm_pgoff * PAGE_SIZE)
#define NV_VMA_PGOFF(vma) ((vma)->vm_pgoff)
#define NV_VMA_PRIVATE(vma) ((vma)->vm_private_data)
#define NV_PGPROT_READ_ONLY(prot) ((prot) & ~VM_WRITE)
#define NV_MEMORY_UNCACHED 0
#define NV_MIN(a, b) ((a) < (b) ? (a) : (b))
#ifndef nv_printf
#define nv_printf(...) ((void)0)
#endif
#define pgprot_val(prot) (prot)
#ifndef J5
static bool disable_iomap_wc;
#define rm_disable_iomap_wc() disable_iomap_wc
#endif
#define nv_encode_caching(prot, type) ((prot) | ((type) << 8))
#define WARN_ON(x) assert(!(x))
#define BUG_ON(x) assert(!(x))
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, value) ((x) = (value))
#define smp_store_release(field, value) (*(field) = (value))
#define smp_load_acquire(field) (*(field))
#define NV_KFREE(ptr, size) free(ptr)
#define os_free_mem(ptr) free(ptr)
#define os_mem_set memset
#define NV_KZALLOC(ptr, size) ((ptr) = calloc(1, size))
#define GFP_KERNEL 0
#define kzalloc(size, flags) calloc(1, size)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define time_after_eq(a, b) ((long)((a) - (b)) >= 0)
#define KERNEL_VERSION(a, b, c) (((a) << 16) | ((b) << 8) | (c))
#ifndef LINUX_VERSION_CODE
#define LINUX_VERSION_CODE KERNEL_VERSION(7, 4, 0)
#endif

struct list_head {
    struct list_head *next, *prev;
};
#define LIST_HEAD(name) struct list_head name = { &name, &name }
#define list_entry(p, type, member) ((type *)((char *)(p) - offsetof(type, member)))
#define list_first_entry(head, type, member) list_entry((head)->next, type, member)
#define container_of list_entry
#define list_for_each_entry(p, head, member) \
    for (p = list_entry((head)->next, __typeof__(*p), member); \
         &(p)->member != (head); \
         p = list_entry((p)->member.next, __typeof__(*p), member))
#define list_for_each_entry_safe(p, n, head, member) \
    for (p = list_entry((head)->next, __typeof__(*p), member), \
         n = list_entry((p)->member.next, __typeof__(*p), member); \
         &(p)->member != (head); \
         p = n, n = list_entry(n->member.next, __typeof__(*n), member))

static void INIT_LIST_HEAD(struct list_head *head)
{
    head->next = head;
    head->prev = head;
}

static bool list_empty(const struct list_head *head)
{
    return head->next == head;
}

static void list_add_tail(struct list_head *entry, struct list_head *head)
{
    entry->next = head;
    entry->prev = head->prev;
    head->prev->next = entry;
    head->prev = entry;
}

static void list_del(struct list_head *entry)
{
    entry->prev->next = entry->next;
    entry->next->prev = entry->prev;
}

static void list_del_init(struct list_head *entry)
{
    list_del(entry);
    INIT_LIST_HEAD(entry);
}

#define list_del_init_careful list_del_init
static bool list_empty_careful(const struct list_head *head)
{
    return head->next == head && head->prev == head;
}

static void list_splice_init(struct list_head *from, struct list_head *to)
{
    assert(list_empty(to));
    while (!list_empty(from)) {
        struct list_head *entry = from->next;

        list_del(entry);
        list_add_tail(entry, to);
    }
}

struct mutex { bool locked; };
static void mutex_init(struct mutex *lock) { lock->locked = false; }
static void (*before_mutex_lock)(struct mutex *);
static void mutex_lock(struct mutex *lock)
{
    if (before_mutex_lock)
        before_mutex_lock(lock);
    assert(!lock->locked);
    lock->locked = true;
}
static void mutex_unlock(struct mutex *lock) { assert(lock->locked); lock->locked = false; }
typedef struct mutex spinlock_t;
#define spin_lock mutex_lock
#define spin_unlock mutex_unlock

static void mutex_destroy(struct mutex *lock) { assert(!lock->locked); }

struct rw_semaphore { unsigned int readers; bool writer; };

static bool down_read_trylock(struct rw_semaphore *lock)
{
    if (lock->writer)
        return false;
    ++lock->readers;
    return true;
}

static void up_read(struct rw_semaphore *lock) { assert(lock->readers); --lock->readers; }
static void down_write(struct rw_semaphore *lock)
{
    assert(!lock->writer && !lock->readers);
    lock->writer = true;
}
static void up_write(struct rw_semaphore *lock) { assert(lock->writer); lock->writer = false; }
static void refcount_set(refcount_t *refs, unsigned int n) { *refs = n; }
static void refcount_inc(refcount_t *refs) { assert(*refs); ++*refs; }
static unsigned int refcount_read(refcount_t *refs) { return *refs; }
static bool refcount_dec_and_test(refcount_t *refs) { assert(*refs); return --*refs == 0; }
static void refcount_dec(refcount_t *refs) { assert(*refs > 1); --*refs; }

static NV_STATUS os_alloc_mem(void **ptr, NvU64 size)
{
    *ptr = malloc(size);
    return *ptr == NULL ? ENOMEM : NV_OK;
}

typedef struct {
    NvU64 start, size;
} MemoryRange;

typedef struct {
    unsigned int numRanges;
    MemoryRange *pRanges;
} MemoryArea;

typedef struct nv_linux_state {
    unsigned int flags;
    struct rw_semaphore dma_buf_rm_lock;
    bool dma_buf_revoked;
    bool dma_buf_orderly_detached;
#ifndef ASYNC_NOTIFY
    bool dma_buf_pins_closed;
    unsigned int dma_buf_pins;
#endif
    struct list_head dma_buf_exports;
    spinlock_t dma_buf_exports_lock;
    struct device *dev;
    struct pci_dev *pci_dev;
} nv_linux_state_t, nv_state_t;

#define NV_GET_NVL_FROM_NV_STATE(nv) (nv)
static bool NVreg_EnableSurpriseRemoval = true;
static bool nv_pci_dev_is_lost(const struct pci_dev *dev) { (void)dev; return false; }

struct vm_area_struct;
struct address_space { struct { struct vm_area_struct *vmas[4]; } i_mmap; };
static bool i_mmap_trylock_read(struct address_space *mapping) { (void)mapping; return true; }
static void i_mmap_unlock_read(struct address_space *mapping) { (void)mapping; }
struct rb_node { struct rb_node *next; };
#define rb_entry list_entry
#define rb_first_cached(root) test_rb_first((root)->vmas)
static struct rb_node *rb_next(struct rb_node *node) { return node->next; }
static void (*sleep_hook)(void);
static unsigned int retry_sleeps;
static unsigned long jiffies;
static void advance_publication(unsigned long delay)
{
    assert(delay > 0 && ++retry_sleeps < 2000);
    jiffies += delay;
    if (sleep_hook) sleep_hook();
}
static void msleep(unsigned int ms) { advance_publication(ms / 10); }

struct inode { struct address_space *i_mapping; unsigned int refs; };
struct dentry { unsigned int d_lockref; };
struct file { struct inode *inode; unsigned int f_ref; struct dentry *dentry; };
struct dma_resv {
    bool locked, fence_pending, initialized;
    unsigned long signal_at;
    struct file *owner;
};
static unsigned int fence_waits;
static unsigned int release_count;
static void (*run_notify)(void);
struct dma_buf_attachment;
struct dma_buf {
    void *priv;
    struct file *file;
    struct dma_resv *resv;
    struct dma_buf_attachment *attachments[2];
};
struct dma_buf_attach_ops {
    void (*move_notify)(struct dma_buf_attachment *);
    void (*invalidate_mappings)(struct dma_buf_attachment *);
};
struct device { const char *name; bool removable, unmap_on_notify; unsigned int refs; };
struct sg_table { struct device *dev; };
struct pci_dev { unsigned int class, vendor, device, dma_mask; struct device dev; };
struct dma_buf_attachment {
    struct dma_buf *dmabuf;
    struct device *dev;
    bool peer2peer;
    const struct dma_buf_attach_ops *importer_ops;
    void *priv;
};

static bool lockref_get_not_zero(unsigned int *refs)
{
    return *refs && ++*refs;
}
static void dput(struct dentry *dentry) { assert(dentry->d_lockref); --dentry->d_lockref; }
static struct device *get_device(struct device *dev) { ++dev->refs; return dev; }
static void put_device(struct device *dev) { assert(dev->refs); --dev->refs; }
static void get_dma_buf(struct dma_buf *buf) { assert(buf->file->f_ref); ++buf->file->f_ref; }
static void (*last_put)(struct dma_buf *);
static void dma_buf_put(struct dma_buf *buf)
{
    assert(buf->file->f_ref);
    if (!--buf->file->f_ref) {
        assert(last_put);
        last_put(buf);
    }
}
static void dma_resv_init(struct dma_resv *resv) { resv->initialized = true; }
static void dma_resv_fini(struct dma_resv *resv)
{
    assert(resv->initialized && !resv->locked);
    resv->initialized = false;
}
static void dma_resv_lock(struct dma_resv *resv, void *ctx) { assert(!ctx && !resv->locked); resv->locked = true; }
static bool dma_resv_trylock(struct dma_resv *resv)
{
    if (resv->locked)
        return false;
    dma_resv_lock(resv, NULL);
    return true;
}
static void dma_resv_unlock(struct dma_resv *resv) { assert(resv->locked); resv->locked = false; }

#define DMA_RESV_USAGE_BOOKKEEP 3
#define MAX_SCHEDULE_TIMEOUT __LONG_MAX__
static bool dma_resv_test_signaled(struct dma_resv *resv, int usage)
{
    assert(usage == DMA_RESV_USAGE_BOOKKEEP && !release_count);
    assert(resv->initialized ||
           (resv->owner && (resv->owner->f_ref > 1 || resv->owner->dentry->d_lockref > 1)));
    return !resv->fence_pending;
}
static long dma_resv_wait_timeout(struct dma_resv *resv, int usage, bool interruptible, long timeout)
{
    assert(usage == DMA_RESV_USAGE_BOOKKEEP && !release_count);
    assert(!interruptible && timeout > 0);
    ++fence_waits;
    if (run_notify)
        run_notify();
    if (!resv->fence_pending)
        return 1;
    if (timeout == MAX_SCHEDULE_TIMEOUT) {
        resv->fence_pending = false;
        return 1;
    }
    if (resv->signal_at && resv->signal_at <= jiffies + timeout) {
        jiffies = resv->signal_at;
        resv->fence_pending = false;
        return 1;
    }
    jiffies += timeout;
    return 0;
}

static void dma_buf_invalidate_mappings(struct dma_buf *buf)
{
    assert(buf->resv->locked);
    for (size_t i = 0; i < sizeof(buf->attachments) / sizeof(buf->attachments[0]); i++) {
        struct dma_buf_attachment *attachment = buf->attachments[i];

        if (attachment && attachment->importer_ops) {
#if LINUX_VERSION_CODE < KERNEL_VERSION(7, 1, 0)
            if (attachment->importer_ops->move_notify)
                attachment->importer_ops->move_notify(attachment);
#else
            if (attachment->importer_ops->invalidate_mappings)
                attachment->importer_ops->invalidate_mappings(attachment);
#endif
        }
    }
}

#define dma_buf_move_notify dma_buf_invalidate_mappings
#define zap_vma_ptes zap_special_vma_range
#define dev_is_removable(dev) ((dev)->removable)
#define dev_name(dev) ((dev)->name)
#define HZ 100
#define msecs_to_jiffies(ms) ((unsigned long)(ms) * HZ / 1000)
#define time_before(a, b) (!time_after_eq(a, b))

struct work_struct { void (*fn)(struct work_struct *); };
struct workqueue_struct { struct work_struct *pending[2]; };
#if defined(J5) || defined(ASYNC_NOTIFY)
static struct workqueue_struct notify_queue;
#endif
#define INIT_WORK(work, function) ((work)->fn = (function))
static bool queue_work(struct workqueue_struct *queue, struct work_struct *work)
{
    for (size_t i = 0; i < sizeof(queue->pending) / sizeof(queue->pending[0]); ++i) {
        if (!queue->pending[i]) {
            queue->pending[i] = work;
            return true;
        }
    }
    abort();
}

static void schedule_timeout_uninterruptible(unsigned long delay)
{
    if (run_notify)
        run_notify();
#ifndef J5
    if (sleep_hook)
        advance_publication(delay);
    else
#endif
        jiffies += delay;
}

typedef struct { unsigned int wakes; } wait_queue_head_t;
static unsigned int wait_intervals;
static void (*wait_hook)(void);
static void init_waitqueue_head(wait_queue_head_t *queue) { queue->wakes = 0; }
static void wake_up(wait_queue_head_t *queue) { ++queue->wakes; }
static void wait_for_importer(wait_queue_head_t *queue, unsigned long timeout)
{
    (void)queue;
    assert(timeout > 0 && timeout <= 30 * HZ && ++wait_intervals < 1000);
    if (run_notify)
        run_notify();
    if (wait_hook)
        wait_hook();
}
#define wait_event_timeout(queue, condition, timeout) \
    ((condition) ? 1 : (wait_for_importer(&(queue), timeout), \
                       (condition) ? 1 : (jiffies += (timeout), 0)))

#ifdef J5
static void importer_warning(struct device *gpu, const char *format, const char *peer);
static void importer_info(struct device *gpu, const char *message);
static void importer_error(struct device *gpu, const char *message);
#define dev_warn importer_warning
#define dev_err importer_error
#define dev_info_once(dev, message) do { \
    static bool printed; \
    if (!printed) { \
        printed = true; \
        importer_info(dev, message); \
    } \
} while (0)
#else
#define dev_warn(dev, message, name) ((void)(dev), (void)(message), (void)(name))
#define dev_err(dev, ...) ((void)(dev))
#define dev_info_once(...) ((void)0)
#endif
#define dev_warn_ratelimited(...) ((void)0)

static void *rm_dma_buf_retain_sysmem(void *);
static bool nv_pci_hold_dma_buf_bar(nv_linux_state_t *);

#ifndef J5
static void *rm_dma_buf_retain_sysmem(void *info) { (void)info; abort(); }
static bool nv_pci_hold_dma_buf_bar(nv_linux_state_t *nv) { (void)nv; abort(); }
#endif
struct mm_struct {
    struct vm_area_struct *pending;
    unsigned int refs, busy_tries;
    bool stuck;
};
struct vm_fault { struct vm_area_struct *vma; unsigned long address, pgoff; };
struct vm_operations_struct {
    void (*open)(struct vm_area_struct *);
    void (*close)(struct vm_area_struct *);
    vm_fault_t (*fault)(struct vm_fault *);
};

struct vm_area_struct {
    unsigned long vm_start, vm_end, vm_pgoff, vm_flags, vm_page_prot;
    void *vm_private_data;
    const struct vm_operations_struct *vm_ops;
    struct mm_struct *vm_mm;
    struct address_space *mapping;
    NvU64 ptes[2];
    bool published;
    struct { struct rb_node rb; } shared;
};

static struct rb_node *test_rb_first(struct vm_area_struct **vmas)
{
    struct rb_node *first = NULL, **next = &first;
    for (unsigned int i = 0; i < 4; i++) {
        if (vmas[i]) {
            *next = &vmas[i]->shared.rb;
            next = &(*next)->next;
        }
    }
    *next = NULL;
    return first;
}

static void nv_vm_flags_set(struct vm_area_struct *vma, unsigned long flags)
{
    vma->vm_flags |= flags;
}

static void nv_vm_flags_clear(struct vm_area_struct *vma, unsigned long flags)
{
    vma->vm_flags &= ~flags;
}

static void publish_vma(struct mm_struct *mm)
{
    struct vm_area_struct *vma = mm->pending;

    if (vma == NULL)
        return;

    for (size_t i = 0; i < sizeof(vma->mapping->i_mmap.vmas) / sizeof(vma->mapping->i_mmap.vmas[0]); i++) {
        if (vma->mapping->i_mmap.vmas[i] == NULL) {
            vma->mapping->i_mmap.vmas[i] = vma;
            vma->published = true;
            mm->pending = NULL;
            return;
        }
    }
    abort();
}

/* Model acquisition after the mmap syscall finishes publishing its VMA. */
static bool blocking_mmap_lock;
static void mmap_read_lock(struct mm_struct *mm)
{
    blocking_mmap_lock |= mm->stuck || mm->busy_tries;
    publish_vma(mm);
}
static bool mmap_read_trylock(struct mm_struct *mm)
{
    if (mm->stuck)
        return false;
    if (mm->busy_tries) {
        --mm->busy_tries;
        return false;
    }
    publish_vma(mm);
    return true;
}
static void mmap_read_unlock(struct mm_struct *mm) { assert(mm->pending == NULL); }
static void mmgrab(struct mm_struct *mm) { assert(mm->refs); ++mm->refs; }
static void mmdrop(struct mm_struct *mm) { assert(mm->refs); --mm->refs; }
static struct inode *file_inode(struct file *file) { return file->inode; }
static void ihold(struct inode *inode) { assert(inode->refs); ++inode->refs; }
static void iput(struct inode *inode) { if (inode) { assert(inode->refs); --inode->refs; } }
static bool fail_tracking_alloc;
#define GFP_NOWAIT 1
#define __GFP_NOWARN 2
static void *kmalloc(size_t size, int flags)
{
    (void)flags;
    return fail_tracking_alloc ? NULL : malloc(size);
}
static void kfree(void *ptr) { free(ptr); }

static void zap_special_vma_range(struct vm_area_struct *vma, unsigned long start, unsigned long len)
{
    assert(vma->vm_flags & VM_PFNMAP);
    for (unsigned long addr = start; addr < start + len; addr += PAGE_SIZE)
        vma->ptes[(addr - vma->vm_start) / PAGE_SIZE] = 0;
}

static void unmap_mapping_range(struct address_space *mapping, NvU64 start, NvU64 len, int even_cows)
{
    assert(start == 0 && len == 0 && even_cows);
    for (size_t i = 0; i < sizeof(mapping->i_mmap.vmas) / sizeof(mapping->i_mmap.vmas[0]); i++) {
        struct vm_area_struct *vma = mapping->i_mmap.vmas[i];

        if (vma != NULL)
            zap_special_vma_range(vma, vma->vm_start, NV_VMA_SIZE(vma));
    }
}

static unsigned int fail_pfn;
static int nv_remap_page_range(struct vm_area_struct *vma, unsigned long addr,
                               NvU64 phys, NvU64 len, unsigned long prot)
{
    assert(prot == vma->vm_page_prot);
    if (phys / PAGE_SIZE == fail_pfn)
        return -ENOMEM;

    vma->vm_flags |= VM_IO | VM_PFNMAP;
    for (NvU64 offset = 0; offset < len; offset += PAGE_SIZE)
        vma->ptes[(addr + offset - vma->vm_start) / PAGE_SIZE] = (phys + offset) / PAGE_SIZE;
    return 0;
}

static vm_fault_t nv_insert_pfn(struct vm_area_struct *vma, unsigned long addr, NvU64 pfn)
{
    assert(vma->published && (vma->vm_flags & (VM_IO | VM_PFNMAP)) == (VM_IO | VM_PFNMAP));
    vma->ptes[(addr - vma->vm_start) / PAGE_SIZE] = pfn;
    return 0;
}

struct nv_dma_buf_file_private;
static NV_STATUS nv_dma_buf_get_phys_addresses(struct nv_dma_buf_file_private *, NvU32, NvU32);
static void nv_dma_buf_put_phys_addresses(struct nv_dma_buf_file_private *, NvU32, NvU32);
static const struct vm_area_struct *check_before_release[2];
static bool ptes_present_at_release;

static void rm_dma_buf_unmap_mem_handle(nvidia_stack_t *sp, nv_state_t *nv, NvHandle client,
                                       NvHandle handle, NvU8 type, void *info, bool is_static,
                                       MemoryArea area)
{
    assert(!sp && nv->dma_buf_revoked && client == 1 && !handle);
    assert(!type && area.numRanges == 2);
#ifndef J5
    assert(!info && !is_static);
#else
    (void)info;
    (void)is_static;
#endif
    for (size_t i = 0; i < 2; i++) {
        const struct vm_area_struct *vma = check_before_release[i];

        if (vma != NULL && (vma->ptes[0] || vma->ptes[1]))
            ptes_present_at_release = true;
    }
    ++release_count;
}

static void rm_dma_buf_put_client_and_device(nvidia_stack_t *sp, nv_state_t *nv,
                                            NvHandle client, NvHandle dev, NvHandle sub, void *mig)
{
    (void)sp;
    (void)nv;
    (void)client;
    (void)dev;
    (void)sub;
    (void)mig;
    abort();
}

#if defined(BOUNDED_REVOKE) && !defined(ASYNC_NOTIFY) && !defined(J5)
static bool NVreg_AllowPinnedRemovableExport;
#endif
#include "driver.inc"

static NV_STATUS nv_dma_buf_get_phys_addresses(nv_dma_buf_file_private_t *priv, NvU32 start, NvU32 n)
{
    assert(start == 0 && n == 1 && priv->lock.locked);
    ++priv->handles[0].phys_refcount;
    return NV_OK;
}

static void nv_dma_buf_put_phys_addresses(nv_dma_buf_file_private_t *priv, NvU32 start, NvU32 n)
{
    assert(start == 0 && n == 1 && priv->lock.locked);
    assert(priv->handles[0].phys_refcount);
    --priv->handles[0].phys_refcount;
}

#ifndef J5
static struct vm_area_struct *retry_vma;
static bool close_on_retry;
static void finish_pending_vma(void)
{
    assert(!release_count);
    if (close_on_retry) {
        zap_special_vma_range(retry_vma, retry_vma->vm_start, NV_VMA_SIZE(retry_vma));
        retry_vma->vm_mm->pending = NULL;
        retry_vma->vm_ops->close(retry_vma);
        retry_vma->vm_private_data = NULL;
    } else {
        publish_vma(retry_vma->vm_mm);
    }
    sleep_hook = NULL;
}

static vm_fault_t access_page(struct vm_area_struct *vma, size_t page)
{
    struct vm_fault fault = {
        .vma = vma, .address = vma->vm_start + page * PAGE_SIZE, .pgoff = vma->vm_pgoff + page,
    };

    if (vma->ptes[page])
        return 0;
    /* Linux do_fault() returns SIGBUS for an empty PTE and no fault callback. */
    return vma->vm_ops->fault ? vma->vm_ops->fault(&fault) : VM_FAULT_SIGBUS;
}

int main(int argc, char **argv)
{
    nv_linux_state_t nv = { .flags = NV_FLAG_INITIALIZED };
    struct pci_dev pdev = {0};
    struct address_space mapping = {0};
    struct inode inode = { .i_mapping = &mapping, .refs = 1 };
    struct file file = { .inode = &inode };
    struct mm_struct mm = { .refs = 1 }, other_mm = { .refs = 1 };
    struct vm_area_struct vma = {
        .vm_start = PAGE_SIZE, .vm_end = 3 * PAGE_SIZE, .vm_pgoff = 1,
        .vm_flags = VM_WRITE | VM_MAYWRITE, .vm_page_prot = VM_WRITE,
        .vm_mm = &mm, .mapping = &mapping,
    };
    struct vm_area_struct alias = vma;
    MemoryRange ranges[] = {
        { .start = 10 * PAGE_SIZE, .size = 2 * PAGE_SIZE },
        { .start = 20 * PAGE_SIZE, .size = 2 * PAGE_SIZE },
    };
    nv_dma_buf_file_private_t *priv = nv_dma_buf_alloc_file_private(1);
    nv_dma_buf_mem_handle_t *handle;
    struct dma_buf buf = { .priv = priv, .file = &file };
    bool healthy, partial, pending, stuck, past_deadline, tracking_oom;

    assert(argc == 2 && priv);
    handle = priv->handles;
    healthy = strncmp(argv[1], "healthy", strlen("healthy")) == 0;
    pdev.dev.removable = strcmp(argv[1], "healthy-removable") == 0;
    disable_iomap_wc = pdev.dev.removable;
    partial = strcmp(argv[1], "partial") == 0;
    tracking_oom = strcmp(argv[1], "pending-tracking-oom") == 0;
    fail_tracking_alloc = strcmp(argv[1], "healthy-tracking-oom") == 0;
    NVreg_EnableSurpriseRemoval = strcmp(argv[1], "healthy") != 0;
    nv.pci_dev = &pdev;
    past_deadline = strcmp(argv[1], "pending-past-deadline") == 0;
    pending = strcmp(argv[1], "pending") == 0 || strcmp(argv[1], "contended") == 0 ||
              strcmp(argv[1], "pending-stuck") == 0 || strcmp(argv[1], "closing") == 0 ||
              past_deadline || tracking_oom;
    stuck = strcmp(argv[1], "stuck") == 0 || strcmp(argv[1], "pending-stuck") == 0 ||
            strcmp(argv[1], "closing") == 0 || past_deadline || tracking_oom;
    INIT_LIST_HEAD(&nv.dma_buf_exports);
    priv->nv = &nv;
    priv->h_client = 1;
    priv->total_objects = priv->num_objects = 1;
    priv->total_size = priv->attached_size = 4 * PAGE_SIZE;
    priv->map_attrs.can_mmap = true;
    priv->map_attrs.read_only_mem = true;
    priv->map_attrs.cache_type = 3;
    handle->memArea = (MemoryArea){ .numRanges = 2, .pRanges = ranges };
#ifndef STOCK
    handle->owns_ranges = true;
#endif

    if (healthy) {
        struct vm_area_struct failed = vma;

        fail_pfn = 20;
        int ret = nv_dma_buf_mmap(&buf, &failed);
        printf("mmap with remap failure: %d %ju\n", ret, (uintmax_t)handle->phys_refcount);
        if (ret == 0)
            failed.vm_ops->close(&failed);
        if (failed.vm_flags & VM_PFNMAP)
            zap_special_vma_range(&failed, failed.vm_start, NV_VMA_SIZE(&failed));
        fail_pfn = 0;
    }

    assert(nv_dma_buf_mmap(&buf, &vma) == 0);
    printf("PTEs immediately after mmap: %ju %ju\n",
           (uintmax_t)vma.ptes[0], (uintmax_t)vma.ptes[1]);
    mm.pending = &vma;
    publish_vma(&mm);
    assert(access_page(&vma, 0) == 0 && access_page(&vma, 1) == 0);
    assert(vma.ptes[0] == 11 && vma.ptes[1] == 20);

    if (healthy) {
        struct vm_area_struct split = vma;

        assert(vma.vm_page_prot == (disable_iomap_wc ? 0 : (3 << 8)) &&
               !(vma.vm_flags & (VM_WRITE | VM_MAYWRITE)));
        printf("mapped: %ju %ju %lu %lu %ju\n", (uintmax_t)vma.ptes[0],
               (uintmax_t)vma.ptes[1], vma.vm_flags, vma.vm_page_prot,
               (uintmax_t)handle->phys_refcount);
        vma.vm_ops->open(&split);
        split.ptes[0] = 0;
        printf("split reference and empty-PTE fault: %ju %u\n",
               (uintmax_t)handle->phys_refcount, access_page(&split, 0));
        split.vm_ops->close(&split);
        vma.vm_ops->close(&vma);
        printf("unmapped: %ju\n", (uintmax_t)handle->phys_refcount);
#ifdef STOCK
        nv_dma_buf_free_file_private(priv);
#else
        nv_dma_buf_put_file_private(priv);
#endif
        assert(mm.refs == 1 && inode.refs == 1);
        return 0;
    }

#ifndef STOCK
    if (partial) {
        fail_pfn = 20;
        int ret = nv_dma_buf_mmap(&buf, &alias);
        bool cleared = ret == -ENOMEM && !alias.ptes[0] && !alias.ptes[1];

        if (ret == 0)
            alias.vm_ops->close(&alias);
        vma.vm_ops->close(&vma);
        nv_dma_buf_put_file_private(priv);
        assert(mm.refs == 1 && other_mm.refs == 1 && inode.refs == 1);
        printf("%s J4 partial: failed mmap clears PTEs before returning to the MM\n",
               cleared ? "PASS" : "FAIL");
        return cleared ? 0 : 1;
    }

    alias.vm_mm = &other_mm;
    fail_tracking_alloc = tracking_oom;
    assert(nv_dma_buf_mmap(&buf, &alias) == 0);
    bool alias_eager = alias.ptes[0] == 11 && alias.ptes[1] == 20;
    other_mm.pending = &alias;
    if (!pending) {
        publish_vma(&other_mm);
        assert(access_page(&alias, 0) == 0 && access_page(&alias, 1) == 0);
    }
    other_mm.busy_tries = strcmp(argv[1], "contended") == 0 ? 3 : 0;
    other_mm.stuck = stuck;
    if (pending && stuck && !past_deadline) {
        retry_vma = &alias;
        close_on_retry = strcmp(argv[1], "closing") == 0;
        sleep_hook = finish_pending_vma;
    }
    /* PCI teardown has already used part of the shared window. */
    if (past_deadline)
        jiffies = 11 * HZ + 1;
    unsigned long revoke_started = jiffies;
    unsigned long deadline = 30 * HZ;
    check_before_release[0] = &vma;
    check_before_release[1] = &alias;
    refcount_set(&priv->refs, 2);
    list_add_tail(&priv->export_entry, &nv.dma_buf_exports);
    nv.dma_buf_revoked = true;
#ifdef ASYNC_NOTIFY
    nv_dma_buf_revoke(&nv, NULL, deadline, &notify_queue);
#elif defined(BOUNDED_REVOKE)
    nv_dma_buf_revoke(&nv, NULL, deadline);
#else
    nv_dma_buf_revoke(&nv, NULL);
#endif
    bool ok = alias_eager && release_count == 1 && !blocking_mmap_lock && jiffies <= deadline;
    if (past_deadline) {
        /* The stuck VMA is outside i_mmap when teardown zaps the address_space. */
        ok &= jiffies == deadline && !alias.published && ptes_present_at_release &&
              alias.ptes[0] == 11 && alias.ptes[1] == 20;
    } else {
        ok &= !ptes_present_at_release;
        if (!pending)
            ok &= jiffies == revoke_started;
        if (stuck && pending)
            ok &= jiffies > revoke_started && jiffies < deadline;
    }
    publish_vma(&other_mm);
    struct vm_area_struct *exports[] = { &vma, &alias };

    for (size_t i = 0; i < (past_deadline ? 1 : sizeof(exports) / sizeof(exports[0])); i++) {
        for (size_t page = 0; page < 2; page++) {
            bool present = exports[i]->ptes[page] != 0;
            vm_fault_t result = access_page(exports[i], page);

            if (present || result != VM_FAULT_SIGBUS || exports[i]->ptes[page])
                ok = false;
        }
        if (exports[i]->vm_private_data)
            exports[i]->vm_ops->close(exports[i]);
    }
    if (past_deadline)
        alias.vm_ops->close(&alias);
    assert(nv_dma_buf_mmap(&buf, &alias) == -ENODEV);
    nv_dma_buf_put_file_private(priv);
    assert(mm.refs == 1 && other_mm.refs == 1 && inode.refs == 1);
    if (ok && past_deadline)
        printf("PASS J4 %s: published PTEs zapped, unpublished VMA reaches the shared deadline\n", argv[1]);
    else if (ok)
        printf("PASS J4 %s: PTEs removed before range release, subsequent faults SIGBUS\n", argv[1]);
    else
        printf("FAIL J4 %s: range releases=%u, PTEs present at release=%d, elapsed=%lu ms\n",
               argv[1], release_count, ptes_present_at_release, jiffies * 1000 / HZ);
    return ok ? 0 : 1;
#else
    (void)alias;
    (void)other_mm;
    (void)partial;
    (void)pending;
    (void)stuck;
    abort();
#endif
}
#endif
