# Native DMA-BUF import policy on Linux 7.x

On a removable PCI GPU, nvidia.ko refuses static attachments to native VRAM
exports with `-EOPNOTSUPP`. The refusal is reported once in the kernel log.
The policy uses `dev_is_removable()` on the exporting PCI device. Revocable
importers supply `move_notify` on Linux 7.0 or `invalidate_mappings` on later
kernels. NVIDIA GPU importers of VRAM exports first receive the stock
`-ENOTSUPP` refusal and diagnostic, including static importers on removable
GPUs. Native exports retain the stock DMA-BUF locking contract.

RM classifies each duplicated memory handle as system memory, framebuffer
memory, or peer MMIO from its memory descriptor. The exporter caches that
classification, rejects mixed backing, and admits attachments only after the
export is complete. The check covers VRAM mapped through BAR1 and coherent
VRAM mapped through struct pages. System-memory and peer MMIO exports,
unpinned dynamic imports, and non-removable GPUs follow the stock admission
rules.

## Removal

On confirmed physical loss with surprise-removal handling enabled, the
PCI path closes admission immediately, before queuing the revoker. A final
release in this window leaves the export and its reservation on the revoke
list. Its device put also skips ordinary RM cleanup before the GPU enters
the removal list. Importer callbacks run under the DMA reservation lock on a separate
workqueue with independent active-slot accounting from PCI revoke work.
Stalled callbacks from an earlier removal cannot occupy the next removal's
revoke slots. Notification, outstanding mappings whose backing cannot
be retained, and VRAM reservation fences share the 30-second deadline from
PCI removal entry. Every 5 seconds the revoker names the waiting importers.
Fence-only waits name previously mapped devices because the reservation can
also contain fences with no attributable importer.

The export record owns the reservation and samples its fences after
checking for unmap. A callback already running at the deadline can finish
after PCI teardown. Its DMA-BUF reference keeps the export and GPU software
state alive. If access is still outstanding at the deadline, the kernel
logs that late peer DMA may target freed memory and recommends a reboot.

Driver-owned system allocations retain an allocation reference until the
final unmap. When backing is retained, removal skips the notifier wait;
the callback's DMA-BUF reference preserves its software state. Mappings
of externally owned system memory and foreign MMIO
use the bounded wait when their backing cannot be retained. Externally
owned memory depends on its owner's lifetime contract.

## CPU mappings

With surprise-removal handling enabled on PCI GPUs, mmap retains the
physical ranges but installs PTEs through a fault callback after VMA
publication. This removes the 20 ms publication retry loop entirely: even
a writer stalled beyond the shared 30-second deadline has no unpublished
PTEs to leave behind. After admission closes and in-flight faults drain,
`unmap_mapping_range` zaps every PTE in the export's address_space before
BAR teardown. A later fault, including on a VMA published after the zap,
returns SIGBUS without touching the freed ranges.

Healthy mappings keep the same PFNs, cache protections, read-only flags,
and physical-range references. PTE population moves to first access;
page-table allocation failure is therefore reported at fault time. With
handling disabled, or on non-PCI devices, mmap keeps eager population.
This timing change needs hardware validation alongside the removal tests.

Importer device references are omitted when handling is disabled or the
exporter is non-PCI. They remain on non-removable PCI GPUs: these GPUs also
support surprise removal, and their fence-only warnings need the importer
name after its final unmap. Dropping those references would lose diagnostics
or require additional lifetime tracking.

## Verification

Run `bash tests/J5/run.sh` and `bash tests/J4/run.sh`. J5 compiles the exporter
callbacks with modeled kernel and RM boundaries. It compares attach, map,
and unmap traces with tag `620.85.02` and checks that native exports report
`dma_buf_is_dynamic() == false`. The Linux 7.0 model exercises both values
of `CONFIG_DMABUF_MOVE_NOTIFY`. The Linux 7.4 model exercises
`invalidate_mappings`.

J5 covers a dead dentry, release before signaled and timed-out fence drains, a fence published just
before the final unmap, and an importer callback that completes after
teardown. It also checks timeout warnings and that multiple exports share
a deadline, and skips the wait for a stalled sysmem notifier. F3 exercises
final release before the revoke worker starts and a second removal while
the first removal's notifiers occupy every modeled per-node active slot.
It also checks both queue-allocation failures and registration unwind.
J4 covers CPU PTE zapping, partial remaps, mmap-lock contention, and a VMA
whose writer stays unpublished beyond the removal deadline.

Use `F3_SOURCE_REF=4bf3f08d`, `J4_SOURCE_REF=4bf3f08d`, or
`J5_SOURCE_REF=4bf3f08d` with the corresponding `tests/<suite>/run.sh` to
reproduce the round-14 failures. Stock comparisons always use `620.85.02`.
Physical unplug, powered eGPU unbind, live DMA,
and PCI re-enumeration require hardware verification.
