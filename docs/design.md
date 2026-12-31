# Design of the final patches

State: 2026-12-31. The exported patches target NVIDIA open GPU kernel modules **620.85.02**, Linux **>= 7.0**.
The code is authoritative. Review and userspace tests are complete; hardware validation of the patched driver is
pending. Re-enumeration and a usable surviving display are goals, not measured results of these patches.

| Patch | Commit | Purpose |
|---|---|---|
| `0001` | B | Fail fast after confirmed GPU loss, drain display users, revoke native exports and track retired generations for every GPU. |
| `0002` | A | Report stock and Thunderbolt-aware classification. No change to RM external policy or PCI removal/shutdown policy. |

Apply B then A, the exported and tested order. Earlier warnings that A alone changes removal policy referred to a
discarded design. The final A adds diagnostics only. See [`findings.md`](findings.md),
[`review-summary.md`](review-summary.md) and [`test-plan.md`](test-plan.md).

## Guiding principle

**Preserve stock behaviour. Accept residual risk whose worst case is no worse than stock, and prefer logs and actual
usage evidence over speculative behaviour changes.** Stock's observed failure is a display-stack hang until reboot.
For a proposed change, compare the worst case of leaving the issue alone with stock before changing behaviour.

Healthy command streams, PUT timing, eager CPU mappings, power management and orderly removal retain stock
semantics. The explicit admission exception is refusal of static native-VRAM importers on removable GPUs while B
is enabled. Software lifetime tracking and reader synchronization also remain present on healthy devices.

## Confirmed loss and the switch

`nv_pci_dev_is_lost()` uses `pci_dev_is_disconnected()` and is disabled by the load-time boolean
`NVreg_EnableSurpriseRemoval=0` (default: 1). NVKMS queries this predicate through the RM/modeset interface. A frozen AER channel,
one all-ones GET/notifier read, or a slow frame is not independently latched as irreversible loss. A recoverable
read keeps stock polling behaviour until loss is confirmed. An Xid-only incident without PCI removal need not
exercise B's removal path.

PCI removal publishes loss before the modeset remove callback can restore the console. The per-device `gpuLost`
latch is irreversible for that generation. Queries under `nvkms_lock` do not acquire sleeping locks. Callback
registration generations prevent a late notification reaching a reloaded nvidia-modeset registration. The private
module ABI handshake carries a revision tag; use matching modules built from the same patched sources.

The switch disables confirmed-loss handling and the removable-VRAM importer refusal. It does not remove the ABI
tag, reader/lifetime bookkeeping, probe identities or invalid-submission guards. Commit A's reporting works with
either switch setting.

## Commit B: display teardown

### NVKMS and push buffers (T1, F1)

Reserve the complete method before writing header/payload, propagate reservation and kickoff failures, and discard
only the unpublished suffix back to the last hardware PUT. PUTs already sent retain stock order and timing, including
ring wraps and tail kicks. The temporary PUT-batching design was removed in J1. Canary and stock-trace tests cover
buffer bounds, underflow, abort/retry and transient inaccessible reads.

Lost devices skip console restore, head shutdown and hardware-facing suspend/resume work. Central per-open lookup
rejects lost devices while free/close paths remain usable. Timers and callbacks are retired with their device.
The global RM client is never reset on replug; only the lost device's own objects are freed. Retained device and
RM callback storage survive until their final safe release.

### DRM lifetimes and PM (T2, F2; J1–J3)

DRM-managed storage and guarded readers follow the PR #1690 lifetime approach. On loss, publish the loss flag and
wake flip waiters, stop admission and drain ordinary per-device readers before core `drm_dev_unplug()`. Drop scanout
framebuffer references in software before unregistering clients, drain plane-fence/PRIME/semaphore callbacks, then
clean up mode objects and the KAPI device. Skip atomic shutdown and ownership release on loss; host mappings and
software resources still get their cleanup. Master set/drop handle NULL private/KAPI state, with either fbdev mode.

On orderly removal, unregister clients while their stock fbdev remove-fb commit can still enter, then unplug and
perform the stock shutdown. This ordering fixes Fable A1 without sending a commit to dead hardware.

Procfs-managed sleep holds the NVKMS PM write lock. KAPI PM waits retry at **20 ms** intervals to observe both rwsem
transitions and late loss without relying on a single wakeup. A task holding per-device reader protection is kept
out of the freezer while it waits and restores its flags on exit. Per-device reader counts allow one lost GPU to
drain independently of a suspended sibling. Lost teardown uses software cleanup and avoids the PM-lock/shared-queue
cycle; orderly removal keeps stock PM locking. A lost suspended GPU balances only its matching registration's
suspend notification so surviving GPUs can resume. The retry interval is not a scheduler-latency guarantee.

## Commit B: native DMA-BUF and removal (T3, F3, J4, J5)

### Admission and backing

With handling enabled, **static importers of native VRAM exports from removable PCI GPUs are refused** with
`-EOPNOTSUPP` and a one-time log. The stock NVIDIA-importer `-ENOTSUPP` refusal is checked first. Both BAR1 VRAM and
coherent VRAM are covered. System-memory, foreign MMIO and non-removable-GPU admission retain stock rules.
Revocable importers provide `move_notify` on Linux 7.0 or `invalidate_mappings` on later kernels. There is no
pinned-importer override, indefinite opt-in wait, BAR hold or custom rescan policy.

Each native export retains its PCI device through its last callback. Orderly detachment stops that old binding
from latching a later disconnect; late VMAs keep stock reference accounting. Driver-owned system allocations can
retain backing until final unmap; externally owned backing still depends on its owner's lifetime contract.

### Revoke, bounds and accepted risk

Confirmed loss closes admission immediately, including the final-release window before the revoke worker starts.
New maps fail. Dynamic importer invalidation runs under the owned reservation on a separate notifier workqueue;
its DMA-BUF reference keeps software state valid if notification outlives PCI teardown. Stalled notifications cannot
consume the PCI revoker's work slots. Fence checks remain necessary after the last unmap.

**Waits on importers, fences and mmap publication are bounded by one shared 30 s deadline from PCI removal entry.**
DRM teardown and loss preparation consume that same budget; an expensive DRM drain can leave no revoke wait time.
Warnings during importer/fence waits recur every 5 s, and expiry reports the residual danger before proceeding.
This is an accepted budget tradeoff (N6), covered by the removal preparation/revoke warning.

**Driver-internal drains are not bounded by 30 s:** the DMA-BUF lock, `flush_work`, DRM reader drains and
`nvkms_lock` end when in-flight driver calls return. PCI teardown joins the revoke worker before releasing its
resources. Thus the deadline is not a guarantee that `.remove` returns within 30 s.

CPU mmap keeps **stock eager PFN insertion**, error timing and cache protections. The revoker uses bounded
publication checks/trylocks, then `unmap_mapping_range` zaps published VMAs before BAR teardown. Later faults on
zapped mappings SIGBUS. A VMA still unpublished at expiry may escape the zap and retain stale PTEs. Late peer DMA
after importer/fence expiry may reach freed or reassigned memory. These are accepted residual risks; the logs
recommend reboot when outstanding access remains. The discarded fault-based mmap design must not be restored as
part of a mechanical port.

If RM already shut down before revoke, snapshot `NV_FLAG_INITIALIZED` under the revoke write lock, skip GPU-dependent
cleanup and log that fact. Each owned range array records its allocator-specific free callback while RM is live;
the skip path still frees it without dereferencing a dead `pGpu` (M7/M8).

### Retired generations and markers

All confirmed-lost GPUs are tracked, independent of external classification. Hold the removed generation's PCI
device and route late ID/identity puts to it. A same-identity replacement probe returns `-EPROBE_DEFER` until the old
generation drains, then the queued retry can bind it. Hardware testing must confirm prompt retry and re-enumeration.
A loss first noticed after the orderly-removal decision takes the stock path; this race is accepted and logged
evidence should guide further work.

Per-GPU procfs information contains `Surprise-removal patch: 1` and
`Surprise-removal handling: enabled|disabled`. Packaging must check both the marker and the intended setting.

## Commit A: reporting only (T4)

Probe caches `pci_is_thunderbolt_attached()` and `dev_is_removable()`. Linux >= 7.0 supplies the helpers directly;
there is no Thunderbolt conftest. The stock classifier body is retained verbatim as `RmCheckGspForExternalGpu`.
Only its positive verdict sets `PDB_PROP_GPU_IS_EXTERNAL_GPU` and `nv->is_external_gpu`, preserving stock
set-on-positive behaviour across repeated adapter initialization. Thunderbolt topology affects diagnostics only;
removability is logged separately and is not part of the reported classification expression.

The notice is emitted once per PCI device generation, on its first classification attempt:

```text
eGPU classification: stock=%d thunderbolt=%d removable=%d -> reported=%d
```

| Stock result | Thunderbolt | Reported verdict | Policy on a fresh binding |
|---|---|---|---|
| 0 | 0 | No | stock-internal |
| 0 | 1 | Yes | stock-internal |
| 1 | 0 | Yes | stock-external |
| 1 | 1 | Yes | stock-external |

Procfs adds `External GPU: Yes|No|Unknown` and
`External GPU policy: unknown|stock-external|stock-internal`. `Unknown` means the classifier has not run.
The notice's `stock=` value is the former design's `gsp` variable; the final log does **not** have a `gsp=` field.

The stock RM query measured **NO** for the RTX 5090 behind bridge 8086:5786 on 12-31, without a positive control
([query instructions](../scripts/egpu-query/README.md)). Expect `reported=1` only if Linux confirms Thunderbolt
ancestry; a `Yes` report with `stock-internal` policy is intentional. The former K1–K3/KQ/KS tracked orderly-removal
extension would not run on this target and was dropped. `RmForceExternalGpu` was removed entirely: even opt-in RM
property changes reached healthy power/thermal policy, loss flags and inaccessible-device checks. A does not alter
PCI removal, RM shutdown, Dynamic Boost or power/clock policy.

Diagnostic limits: stock check errors return false; the notice records the first attempt while procfs may reflect
a later one. The sticky stock policy can remain external after a later negative check. Concurrent procfs reads can
mix report and policy from different attempts; DSM-only initialization may leave `Unknown`. These are diagnostic
limitations accepted at review, not alternate policy modes.

## Portability and exclusions

Recheck these points on every port (N7): `osapi.c` keeps retain/free helpers in
`.text.rm_dma_buf_unmap_mem_handle` via section attributes so RM linking retains them; native mmap publication walks
the mm-internal `i_mmap` tree using `rb_first_cached` and `shared.rb`; three `LINUX_VERSION_CODE < 7.1` branches
select the DMA-BUF notification API in notify, attach and ops setup. A clean patch apply does not validate these
contracts. See [`CONTEXT.md`](CONTEXT.md#porting-to-a-new-driver-version).

PR #1688 RM fast-fail/log-storm handling, UVM loss guards and PCIe link stability are deferred. No Xid suppression,
`intr.c` loss-property write, `nv_system_pm_lock` bypass, global-client reinit, automatic reset, or surprise unbind
is included. A's old override and B's pinned-importer override are separate discarded proposals. Historical review
specifications describe intermediate policies; the final patches and this design supersede them.
