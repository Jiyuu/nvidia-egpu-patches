/* SPDX-License-Identifier: MIT */
/* Model the kernel and RM boundaries around the actual exporter callbacks. */
#include <pthread.h>
#define J5
static void stock_diagnostic(int level, const char *format, ...);
#define nv_printf stock_diagnostic
#define __ro_after_init
#define module_param(name, type, mode) _Static_assert(mode == 0444, "parameter must be read-only")
#define MODULE_PARM_DESC(name, description)
#include "../J4/mmap.c"

static nv_state_t *old_gpu;
static unsigned int backing_refs, notifications, dma_maps, info_messages;
static unsigned int warnings[100], timeout_errors;
static unsigned long error_at;
static bool adapter_removed;
static const char *attach_diagnostic;

static void stock_diagnostic(int level, const char *format, ...)
{
    if (strcmp(format, "NVRM: attaching GPU is not supported\n") == 0)
        attach_diagnostic = format;
}

enum dma_data_direction { DMA_BIDIRECTIONAL };
typedef struct {
    struct { NvU64 start, limit; } addressable_range;
    struct device *dev;
} nv_dma_device_t;

#define ERR_PTR(err) ((void *)(intptr_t)(err))
#define IS_ERR(ptr) ((uintptr_t)(ptr) >= (uintptr_t)-4095)
static bool importer_is_pci = true;
#define dev_is_pci(dev) ((void)(dev), importer_is_pci)
#define to_pci_dev(device) container_of(device, struct pci_dev, dev)
#define rm_is_nvidia_gpu_device(class, subclass, vendor, device) ((vendor) == 0x10de)
#define nv_pci_is_valid_topology_for_direct_pci(...) true
#define nv_grdma_pci_topology_supported(nv, peer) ((void)(nv), (void)(peer), true)
#define sg_free_table(sgt) ((void)(sgt))

#ifndef STOCK
static void j5_list_export(nv_linux_state_t *nv, struct dma_buf *buf)
{
    nv_dma_buf_file_private_t *priv = buf->priv;

    priv->dmabuf = buf;
#ifndef OWN_RESV
    priv->dmabuf_dentry = buf->file->dentry;
#endif
    refcount_inc(&priv->refs);
    list_add_tail(&priv->export_entry, &nv->dma_buf_exports);
}
#endif

static struct sg_table *nv_dma_buf_map_pages(struct device *dev, nv_dma_buf_file_private_t *priv)
{
#ifndef STOCK
    struct nv_dma_buf_dma_mapping *mapping = malloc(sizeof(*mapping));
    struct sg_table *sgt;

    assert(mapping);
    sgt = &mapping->sgt;
#else
    struct sg_table *sgt = malloc(sizeof(*sgt));
#endif

    assert(sgt && priv->nv == old_gpu);
    sgt->dev = dev;
    ++dma_maps;
    return sgt;
}

static struct sg_table *nv_dma_buf_map_pfns(struct device *dev, nv_dma_buf_file_private_t *priv)
{
    return nv_dma_buf_map_pages(dev, priv);
}

static void nv_dma_buf_unmap_pages(struct device *dev, struct sg_table *sgt,
                                  nv_dma_buf_file_private_t *priv)
{
    assert(sgt->dev == dev && priv->nv == old_gpu && dma_maps);
    --dma_maps;
}

static void nv_dma_buf_unmap_pfns(struct device *dev, struct sg_table *sgt,
                                 nv_dma_buf_file_private_t *priv)
{
    nv_dma_buf_unmap_pages(dev, sgt, priv);
}

static void *rm_dma_buf_retain_sysmem(void *info)
{
    if (!info)
        return NULL;
    assert(info == &backing_refs && backing_refs == 1);
    ++backing_refs;
    return info;
}

static void nv_dma_buf_alloc_put(void *alloc)
{
    assert(alloc == &backing_refs && !dma_maps && backing_refs);
    --backing_refs;
}

static void importer_info(struct device *gpu, const char *message)
{
    assert(gpu == old_gpu->dev && !info_messages);
    assert(strstr(message, "static") && strstr(message, "VRAM"));
    attach_diagnostic = message;
    ++info_messages;
}

static void importer_warning(struct device *gpu, const char *format, const char *peer)
{
    assert(gpu == old_gpu->dev && !release_count && !adapter_removed);
    assert(strcmp(peer, "peer-a") == 0 || strcmp(peer, "peer-b") == 0);
    assert(strstr(format, "%s") && strstr(format, "Close the DMA-BUF") &&
           strstr(format, "kill the owning process"));
    assert(jiffies / HZ < sizeof(warnings) / sizeof(warnings[0]));
    warnings[jiffies / HZ] |= strcmp(peer, "peer-a") == 0 ? 1U : 2U;
}

static void importer_error(struct device *gpu, const char *message)
{
    assert(gpu == old_gpu->dev && !release_count && !adapter_removed);
    assert(strstr(message, "late peer DMA may target freed memory; reboot recommended"));
    ++timeout_errors;
    error_at = jiffies;
}

static void nv_dma_buf_undup_mem_handles(nvidia_stack_t *sp, NvU32 start, NvU32 count,
                                         nv_dma_buf_file_private_t *priv)
{
    abort(); /* The revoker took over RM cleanup before the last put. */
}
static void nv_dma_buf_dev_put(nv_state_t *nv, nvidia_stack_t *sp)
{
    assert(nv == old_gpu && nv->dma_buf_revoked && !sp);
}

struct dma_buf_ops {
#if defined(NV_DMA_BUF_OPS_ATTACH_ARG2_DEV)
    int (*attach)(struct dma_buf *, struct device *, struct dma_buf_attachment *);
#else
    int (*attach)(struct dma_buf *, struct dma_buf_attachment *);
#endif
    int (*pin)(struct dma_buf_attachment *);
    void (*unpin)(struct dma_buf_attachment *);
    struct sg_table *(*map_dma_buf)(struct dma_buf_attachment *, enum dma_data_direction);
    void (*unmap_dma_buf)(struct dma_buf_attachment *, struct sg_table *, enum dma_data_direction);
    void (*release)(struct dma_buf *);
};

#include "callbacks.inc"

static void final_file_put(struct dma_buf *buf) { nv_dma_buf_ops.release(buf); }

static bool pin_on_map(const struct dma_buf_attachment *attachment)
{
    return nv_dma_buf_ops.pin &&
           (!attachment->importer_ops ||
            (LINUX_VERSION_CODE < KERNEL_VERSION(7, 1, 0) && !MOVE_NOTIFY));
}

static void importer_unmap(struct dma_buf_attachment *attachment, struct sg_table *sgt)
{
    struct dma_resv *resv = attachment->dmabuf->resv;
    bool locked = resv->locked;

    if (!locked)
        dma_resv_lock(resv, NULL);
    nv_dma_buf_ops.unmap_dma_buf(attachment, sgt, DMA_BIDIRECTIONAL);
    if (pin_on_map(attachment))
        nv_dma_buf_ops.unpin(attachment);
    if (!locked)
        dma_resv_unlock(resv);
}

static struct sg_table *importer_map(struct dma_buf_attachment *attachment)
{
    struct dma_resv *resv = attachment->dmabuf->resv;
    struct sg_table *sgt;
    int rc = 0;

    dma_resv_lock(resv, NULL);
    if (pin_on_map(attachment))
        rc = nv_dma_buf_ops.pin(attachment);
    sgt = rc ? ERR_PTR(rc) : nv_dma_buf_ops.map_dma_buf(attachment, DMA_BIDIRECTIONAL);
    if (!rc && IS_ERR(sgt) && pin_on_map(attachment))
        nv_dma_buf_ops.unpin(attachment);
    dma_resv_unlock(resv);
    return sgt;
}

static struct sg_table *mapped, *waiting_second;
static struct dma_buf_attachment *waiting_attachment, *second_attachment;
static void release_waiting_importer(void)
{
    nv_dma_buf_file_private_t *priv = waiting_attachment->dmabuf->priv;

    assert(!release_count && !adapter_removed && backing_refs == 1);
    assert(!priv->lock.locked && !waiting_attachment->dmabuf->resv->locked);
    if (waiting_second) {
        importer_unmap(second_attachment, waiting_second);
        waiting_second = NULL;
        assert(dma_maps == 1);
        return;
    }
    importer_unmap(waiting_attachment, mapped);
    mapped = NULL;
    sleep_hook = NULL;
}

static void release_after_deadline(void)
{
    /* Let the old repeated mapping wait return so its timing can be checked. */
    if (jiffies >= 30 * HZ)
        release_waiting_importer();
}

static void release_after_first_interval(void)
{
    if (wait_intervals >= 2)
        release_waiting_importer();
}

static void publish_fence_and_unmap(struct mutex *lock)
{
    struct dma_buf *buf = waiting_attachment->dmabuf;
    nv_dma_buf_file_private_t *priv = buf->priv;
    static unsigned int acquisitions;

    if (lock != &priv->lock || ++acquisitions != 2)
        return;
    before_mutex_lock = NULL;
    assert(buf->resv->locked);
    buf->resv->fence_pending = true;
    buf->resv->signal_at = 2 * HZ;
    importer_unmap(waiting_attachment, mapped);
    mapped = NULL;
    buf->attachments[0] = NULL;
    dma_resv_unlock(buf->resv);
}

static bool block_notify, notify_entered, notify_can_return, notify_worker_done, on_worker;
static pthread_t worker;
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t gate_changed = PTHREAD_COND_INITIALIZER;

static void importer_invalidate(struct dma_buf_attachment *attachment)
{
    struct dma_buf *buf = attachment->dmabuf;
    nv_dma_buf_file_private_t *priv = buf->priv;

    assert(buf->resv->locked);
    if (adapter_removed) {
        assert(release_count == 1 && priv->map_attrs.memory_type == NV_MEMORY_TYPE_SYSTEM);
#ifndef STOCK
        assert(!priv->revoke_wait_mappings && backing_refs == 1);
#endif
    } else {
        assert(!release_count);
    }
    ++notifications;
    if (block_notify) {
        if (on_worker) {
            pthread_mutex_lock(&gate);
            notify_entered = true;
            pthread_cond_signal(&gate_changed);
            while (!notify_can_return)
                pthread_cond_wait(&gate_changed, &gate);
            pthread_mutex_unlock(&gate);
            assert(adapter_removed && release_count == 1 && buf->file->f_ref == 2 && buf->priv);
        } else {
            /* Inline notification consumes more than the remaining PCI budget. */
            jiffies += 31 * HZ;
        }
    }
    assert(nv_dma_buf_map(attachment, DMA_BIDIRECTIONAL) == ERR_PTR(-ENODEV));
    if (attachment->dev->unmap_on_notify) {
        importer_unmap(attachment, mapped);
        mapped = NULL;
    }
}

static void *run_worker(void *data)
{
    struct work_struct *work = data;

    on_worker = true;
    work->fn(work);
    pthread_mutex_lock(&gate);
    notify_worker_done = true;
    pthread_cond_signal(&gate_changed);
    pthread_mutex_unlock(&gate);
    return NULL;
}

static void execute_notify_work(void)
{
    struct work_struct *work;

    for (size_t i = 0; i < sizeof(notify_queue.pending) / sizeof(notify_queue.pending[0]); ++i) {
        work = notify_queue.pending[i];
        if (!work)
            continue;
        notify_queue.pending[i] = NULL;
        if (block_notify) {
            assert(!pthread_create(&worker, NULL, run_worker, work));
            pthread_mutex_lock(&gate);
            while (!notify_entered && !notify_worker_done)
                pthread_cond_wait(&gate_changed, &gate);
            pthread_mutex_unlock(&gate);
        } else {
            work->fn(work);
        }
    }
}

static int check(bool ok, const char *scenario)
{
    printf("%s J5 %s\n", ok ? "PASS" : "FAIL", scenario);
    return !ok;
}

int main(int argc, char **argv)
{
    struct pci_dev pdev = {0};
    nv_linux_state_t nv = { .dev = &pdev.dev, .pci_dev = &pdev, .flags = NV_FLAG_INITIALIZED };
    struct dentry dentry = { .d_lockref = 1 };
    struct dentry other_dentry = { .d_lockref = 1 };
    struct file file = { .f_ref = 1, .dentry = &dentry };
    struct file other_file = { .f_ref = 1, .dentry = &other_dentry };
    struct dma_resv resv = { .owner = &file };
    struct dma_resv other_resv = { .owner = &other_file };
    struct dma_buf_attach_ops ops = { .move_notify = importer_invalidate,
                                      .invalidate_mappings = importer_invalidate };
    struct dma_buf_attach_ops no_notify = {0};
    struct pci_dev importer = { .dev.name = "peer-a" };
    struct pci_dev peer = { .dev.name = "peer-b" };
    struct dma_buf_attachment attachment = { .dev = &importer.dev };
    struct dma_buf_attachment other = { .dev = &peer.dev };
    nv_dma_buf_file_private_t *priv = nv_dma_buf_alloc_file_private(1);
    struct dma_buf buf = { .priv = priv, .file = &file, .resv = &resv,
                           .attachments = { &attachment, &other } };
    struct dma_buf other_buf = { .file = &other_file, .resv = &other_resv };
    nv_dma_buf_file_private_t *other_priv = NULL;
    bool healthy, dynamic, delayed, vram, external, foreign, coherent, refuse;
    bool wait_for_unmap, ok, bounded, preunmap, multi_export, dead_dentry, released, publish_on_unmap;
    int rc;

    assert(argc == 2 && priv);
    if (strcmp(argv[1], "exporter-ops") == 0) {
        printf("exporter dynamic=%d unpin=%d\n", nv_dma_buf_ops.pin != NULL,
               nv_dma_buf_ops.unpin != NULL);
        return 0;
    }
    NVreg_EnableSurpriseRemoval = strstr(argv[1], "disabled") == NULL;
    importer_is_pci = strstr(argv[1], "nonpci") == NULL;
    if (strstr(argv[1], "tegra"))
        nv.pci_dev = NULL;
    healthy = strncmp(argv[1], "healthy", strlen("healthy")) == 0;
    refuse = strncmp(argv[1], "refuse", strlen("refuse")) == 0;
    delayed = strstr(argv[1], "delayed") != NULL;
    dynamic = delayed || strstr(argv[1], "dynamic") != NULL;
    foreign = strstr(argv[1], "foreign") != NULL;
    external = strstr(argv[1], "external") != NULL || foreign;
    coherent = strstr(argv[1], "coherent") != NULL;
    vram = coherent || strstr(argv[1], "vram") != NULL;
    bounded = strstr(argv[1], "bounded") != NULL;
    preunmap = strstr(argv[1], "preunmap") != NULL;
    dead_dentry = strstr(argv[1], "dead-dentry") != NULL;
    released = strstr(argv[1], "released-") != NULL;
    publish_on_unmap = strstr(argv[1], "publish-on-unmap") != NULL;
    block_notify = strstr(argv[1], "blocked-notify") != NULL;
    multi_export = strstr(argv[1], "multi-export") != NULL;
    resv.fence_pending = strstr(argv[1], "fenced") != NULL;
    if (resv.fence_pending && !bounded)
        resv.signal_at = 2 * HZ;
    pdev.dev.removable = refuse || strstr(argv[1], "removable");
    if (strstr(argv[1], "-nvidia"))
        importer.vendor = 0x10de;
#ifdef OWN_RESV
    priv->resv.fence_pending = resv.fence_pending;
    priv->resv.signal_at = resv.signal_at;
    buf.resv = &priv->resv;
#endif
    old_gpu = &nv;
    attachment.dmabuf = other.dmabuf = &buf;
    attachment.peer2peer = other.peer2peer = true;
    priv->nv = &nv;
    priv->num_objects = priv->total_objects = 1;
    priv->static_phys_addrs = !vram || coherent;
    priv->map_attrs.mem_has_struct_page = (!vram && !foreign) || coherent;
    priv->map_attrs.memory_type = vram ? NV_MEMORY_TYPE_FRAMEBUFFER : NV_MEMORY_TYPE_SYSTEM;
    if (foreign)
        priv->map_attrs.memory_type = 3;
    priv->skip_p2p_check = priv->map_attrs.memory_type == NV_MEMORY_TYPE_SYSTEM;
    priv->h_client = 1;
    priv->handles[0].memArea.numRanges = 2;
    priv->handles[0].mem_info = external ? NULL : &backing_refs;
    priv->handles[0].phys_refcount = priv->static_phys_addrs;
    backing_refs = 1;
    importer.dev.unmap_on_notify = !delayed;

    if (refuse) {
        if (strstr(argv[1], "no-notify"))
            attachment.importer_ops = &no_notify;
        rc = nv_dma_buf_attach(&buf, &attachment);
        ok = rc == -EOPNOTSUPP && info_messages == 1;
        ok &= nv_dma_buf_attach(&buf, &attachment) == -EOPNOTSUPP && info_messages == 1;
        return check(ok && dma_maps == 0, argv[1]);
    }

    for (unsigned int i = 0; i < (healthy && !dynamic ? 2U : 1U); i++) {
        attachment.importer_ops = strstr(argv[1], "no-notify") ? &no_notify :
                                  (dynamic || i) ? &ops : NULL;
        rc = nv_dma_buf_ops.attach(&buf, &attachment);
        if (healthy)
            printf("%s attach=%d\n", argv[1], rc);
        if (healthy && attach_diagnostic)
            printf("%s", attach_diagnostic);
        if (rc) {
            assert(healthy);
            break;
        }
        mapped = importer_map(&attachment);
        if (healthy)
            printf("map=%d\n", IS_ERR(mapped) ? (int)(intptr_t)mapped : 0);
        if (IS_ERR(mapped))
            return healthy ? 0 : check(false, argv[1]);
        assert(mapped && dma_maps == 1);
        if (!NVreg_EnableSurpriseRemoval) {
            ok = importer.dev.refs == 0;
            importer_unmap(&attachment, mapped);
#ifdef STOCK
            nv_dma_buf_free_file_private(priv);
#else
            nv_dma_buf_put_file_private(priv);
#endif
            return check(ok, argv[1]);
        }
        if (healthy) {
            printf("mapped %u %ju\n", i, (uintmax_t)priv->handles[0].phys_refcount);
            importer_unmap(&attachment, mapped);
            printf("unmapped %u %ju\n", dma_maps, (uintmax_t)priv->handles[0].phys_refcount);
        }
    }
    if (healthy) {
#ifdef STOCK
        nv_dma_buf_free_file_private(priv);
#else
        nv_dma_buf_put_file_private(priv);
#endif
        return 0;
    }

#ifndef STOCK
    wait_for_unmap = (vram || external) && (!dynamic || delayed);
    if (!vram && !dynamic) {
        assert(nv_dma_buf_attach(&buf, &other) == 0);
        waiting_second = importer_map(&other);
        assert(waiting_second && !IS_ERR(waiting_second) && dma_maps == 2);
    }
    INIT_LIST_HEAD(&nv.dma_buf_exports);
    j5_list_export(&nv, &buf);
    priv->handles[0].owns_ranges = true;
    if (multi_export) {
        struct sg_table *peer_map;

        other_priv = nv_dma_buf_alloc_file_private(1);
        assert(other_priv);
        other_priv->nv = &nv;
        other_priv->num_objects = other_priv->total_objects = 1;
        other_priv->map_attrs.memory_type = NV_MEMORY_TYPE_FRAMEBUFFER;
        other_buf.priv = other_priv;
#ifdef OWN_RESV
        other_buf.resv = &other_priv->resv;
#endif
        buf.attachments[1] = NULL;
        other.dmabuf = &other_buf;
        other.importer_ops = &ops;
        assert(nv_dma_buf_attach(&other_buf, &other) == 0);
        peer_map = importer_map(&other);
        assert(peer_map && !IS_ERR(peer_map));
        importer_unmap(&other, peer_map);
        other_buf.resv->fence_pending = true;
        other_file.f_ref = 0; /* The dentry can outlive the original file. */
        j5_list_export(&nv, &other_buf);
    }
    if (preunmap) {
        importer_unmap(&attachment, mapped);
        mapped = NULL;
        buf.attachments[0] = NULL;
    }
    nv.dma_buf_revoked = true;
    if (wait_for_unmap) {
        waiting_attachment = &attachment;
        second_attachment = &other;
        wait_hook = release_waiting_importer;
        if (bounded)
            wait_hook = buf.resv->fence_pending ? release_after_first_interval : release_after_deadline;
        sleep_hook = release_waiting_importer; /* Previous driver polled at 20 ms. */
    }
    if (dead_dentry || released) {
        file.f_ref = 0;
        dentry.d_lockref = 0;
        if (released)
            nv_dma_buf_ops.release(&buf);
    }
    if (publish_on_unmap) {
        waiting_attachment = &attachment;
        dma_resv_lock(buf.resv, NULL);
        before_mutex_lock = publish_fence_and_unmap;
    }
    run_notify = execute_notify_work;
    last_put = final_file_put;
#ifdef ASYNC_NOTIFY
    nv_dma_buf_revoke(&nv, NULL, jiffies + 30 * HZ, &notify_queue);
#else
    nv_dma_buf_revoke(&nv, NULL, jiffies + 30 * HZ);
#endif
    assert(release_count == 1);
    adapter_removed = true;
    --backing_refs; /* RM drops its own allocation reference during teardown. */
    if (!vram && !external && !block_notify)
        execute_notify_work();

    if (dead_dentry || released) {
        ok = jiffies == (bounded ? 30 : 2) * HZ && fence_waits > 0 &&
             timeout_errors == (unsigned int)bounded;
        if (dead_dentry)
            nv_dma_buf_ops.release(&buf);
        return check(ok, argv[1]);
    }
    if (publish_on_unmap) {
        ok = jiffies == 2 * HZ && fence_waits > 0 && !timeout_errors && !mapped;
        nv_dma_buf_put_file_private(priv);
        return check(ok, argv[1]);
    }
    if (block_notify) {
        ok = vram ? jiffies == 30 * HZ && error_at == 30 * HZ && timeout_errors == 1 :
                    jiffies == 0 && timeout_errors == 0 && backing_refs == 1;
        /* System-memory revoke can finish before its notifier is scheduled. */
        if (vram)
            ok &= notify_entered;
        if (!notify_entered && !vram) {
            execute_notify_work();
        }
        ok &= notify_entered && dma_maps == 1 && file.f_ref == 2;
        if (notify_entered) {
            pthread_mutex_lock(&gate);
            notify_can_return = true;
            pthread_cond_signal(&gate_changed);
            pthread_mutex_unlock(&gate);
            assert(!pthread_join(worker, NULL));
            ok &= !dma_maps && file.f_ref == 1 && buf.priv == priv;
            buf.attachments[0] = NULL;
            dma_buf_put(&buf);
            ok &= file.f_ref == 0 && buf.priv == NULL;
        } else {
            if (notify_worker_done)
                assert(!pthread_join(worker, NULL));
            nv_dma_buf_put_file_private(priv);
        }
        return check(ok, argv[1]);
    }

    ok = notifications == (unsigned int)(dynamic && !preunmap) &&
         nv_dma_buf_map(&attachment, DMA_BIDIRECTIONAL) == ERR_PTR(-ENODEV);
    if (bounded || preunmap) {
        const bool mapping_timed_out = bounded && !preunmap && !strstr(argv[1], "fenced");

        ok &= jiffies == (bounded ? 30 : 2) * HZ;
        ok &= timeout_errors == (unsigned int)bounded;
        ok &= buf.resv->fence_pending == (bounded && !mapping_timed_out);
        ok &= (dma_maps != 0) == mapping_timed_out;
        if (bounded)
            for (unsigned int second = 1; second <= 30; second++)
                ok &= warnings[second] == (second % 5 == 0 ? (multi_export ? 3U : 1U) : 0);
        if (mapped)
            importer_unmap(&attachment, mapped);
        nv_dma_buf_put_file_private(priv);
        if (multi_export) {
            ok &= other_buf.resv->fence_pending && !other_file.f_ref && other_dentry.d_lockref == 1;
            nv_dma_buf_put_file_private(other_priv);
        }
        return check(ok && !dma_maps && file.f_ref == 1, argv[1]);
    }
    ok &= !buf.resv->fence_pending;
    if (wait_for_unmap || (dynamic && !delayed)) {
        ok &= dma_maps == 0 && backing_refs == 0 && mapped == NULL && waiting_second == NULL;
        ok &= priv->dma_unmap_wait.wakes >= 1;
    } else {
        ok &= mapped != NULL && backing_refs == 1;
    }

    if (waiting_second != NULL) {
        importer_unmap(&other, waiting_second);
        ok &= dma_maps == 1 && backing_refs == 1;
    }
    if (mapped != NULL)
        importer_unmap(&attachment, mapped);
    ok &= dma_maps == 0 && backing_refs == 0;
    nv_dma_buf_put_file_private(priv);
    return check(ok, argv[1]);
#else
    (void)wait_for_unmap;
    (void)bounded;
    (void)preunmap;
    (void)dead_dentry;
    (void)released;
    (void)publish_on_unmap;
    (void)multi_export;
    (void)other_priv;
    (void)other_buf;
    return 1;
#endif
}
