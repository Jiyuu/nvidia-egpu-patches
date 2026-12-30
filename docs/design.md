# Design of the patches

> **Design intent. Implementation is in progress; the code is authoritative.** This page describes what the patches
> are meant to do, as specified before implementation (2026-12-30). Where the exported patches in `patches/` differ,
> the patches win, and this page should be updated.

Two patches for NVIDIA open GPU kernel modules 620.85.02:

| Patch | Commit | Purpose | Built from tasks |
|---|---|---|---|
| `0001` | **B**, surprise removal | A GPU that is physically gone is torn down without hanging or crashing. The other GPU keeps working. A replug re-enumerates and works without a reboot. | T1 + T2 + T3 |
| `0002` | **A**, classification | A Thunderbolt-attached GPU is classified as external using the kernel's own topology, with the stock GSP verdict as fallback. The verdict is visible in procfs. | T4 |

**Order:** 0001 first, 0002 on top. Never 0002 alone: marking a GPU external skips the stock usage-count wait, and
without 0001 that exposes the stock post-removal use-after-free paths ([`review-summary.md`](review-summary.md#commit-order)).
0002 is installed only after 0001 passes its first hardware surprise-removal test.

Why these patches exist: [`findings.md`](findings.md). Why not PR #985 or #981 as-is: [`review-summary.md`](review-summary.md).

## 1. Hard rules (both patches)

1. **Healthy behaviour must not change.** Every new path is gated on confirmed physical loss of *that* device.
   Orderly unbind, `rmmod`, suspend/resume and transient AER recovery keep the stock behaviour.
2. **All GPUs, not only external ones.** Removal tracking and the bounded wait apply to internal GPUs too: the internal
   GPU's drops wedge the same way ([`findings.md` section 5](findings.md#5-the-same-signature-on-the-internal-gpu-drops)).
3. **Fix the committee blockers, do not carry them over:** B1, B2, M1, M2, #1569, late callbacks, M3.
4. **Not taken from AUR patch 160:** the `nvidia_ctl_open` gating, the `nv_system_pm_lock` bypass, the `intr.c`
   `PDB_PROP_GPU_IS_LOST` write, Xid suppression, RTD3/GC6 policy changes, UVM changes, and the hotplug script, udev
   rule and modprobe blacklist.
5. **Portability.** Few, small hunks at choke points. No edits to generated files (`src/nvidia/generated/*`) unless
   unavoidable. Every new conftest is a real compile test.
6. Each logical piece carries a short comment saying why it exists (e.g. "surprise removal: GPU is gone"), and reused
   work is credited in a comment.
7. No personal data in code, comments or commit messages.

## 2. The loss predicate (shared contract)

Everything in 0001 hangs off one question: **is this device physically gone?**

- **Helper in nvidia.ko**, e.g. `nv_pci_dev_is_lost(pdev)`:
  - `pci_dev_is_disconnected(pdev)` when the kernel has it (conftest; public inline in `include/linux/pci.h` on 7.4,
    line 2748);
  - else `pdev->error_state == pci_channel_io_perm_failure`.
  - **Never** bare `pci_channel_offline()`: it is also true for the *frozen* state of transient AER recovery.
- pciehp sets this state before it calls the driver's remove when the slot reports "Card not present"
  (`pci_walk_bus(parent, pci_dev_set_disconnected, NULL)` in `pciehp_unconfigure_device`).
- **An all-ones (0xFFFFFFFF) read in nvkms aborts the current submission only.** It does not latch anything.
- **The irreversible per-device `gpuLost` flag** is set only:
  - by a new nvidia.ko → nvidia-modeset notification "GPU <id> is lost", called in `nv_pci_remove_helper` **before**
    `nvidia_modeset_remove` when the predicate is true; or
  - after nvkms asks nvidia.ko "is GPU <id> lost?" through a new query callback. The query must be safe to call
    while holding `nvkms_lock` (no sleeping locks).
- Why not latch on one bad read or one timeout: a single inaccessible read is not proof of loss (review round 2), and
  the healthy internal GPU must keep the stock waiting behaviour on a slow frame.

## 3. Patch 0001 (commit B): surprise removal

### 3.1 nvkms fail-fast (task T1)

Files: `src/nvidia-modeset/**`, `kernel-open/nvidia-modeset/**`, the nvidia.ko ↔ nvidia-modeset interface headers,
`kernel-open/nvidia/nv-pci.c` (helper and one call site), `kernel-open/nvidia/nv-modeset-interface.c`, the conftest.

- **Loss interface:** the notification and the query above. A KAPI "device lost" query is added to the KAPI function
  table (`nvKmsKapiGetFunctionsTableInternal`) for nvidia-drm. Both copies of `nvkms-kapi.h` stay identical.
- **Per-device `gpuLost`** in `NVDevEvoRec`, published under the right lock **before** any console restore or head
  shutdown.
- **B1, failed reservation = no writes.** When `nvEvoMakeRoom` cannot reserve room (no room, all-ones GET, NULL core,
  timeout on a lost device, device lost):
  - suppress the method header, **every** payload write (`nvDmaSetEvoMethodData` writes independently of the method
    start), the `fifo_free_count` decrement, and the PUT update / kickoff for that submission;
  - propagate the failure through both boundaries: the method start, and the core-notifier wait wrapper (whose result
    the stock code discards);
  - fix `EvoCheckNotifier`'s dereference of `core` before its NULL check;
  - result: no out-of-bounds write and no count underflow are possible, and the ring invariants hold;
  - a healthy-but-slow GPU keeps the stock wait unless the device is lost.
- **Console restore:** `nvEvoRestoreConsole` returns before `nvShutDownApiHeads` when the device is lost.
- **B2, never touch the global client:** the root/global RM client is allocated, freed and reset only in the stock
  global init/unwind/unload. Lost-device teardown frees only that device's own handles and subtree.
  `nvFindDevEvoByDeviceId` never returns a retired object. There is **no** `nvReinitializeGlobalClientAfterGpuLost`.
- **M1:** `nvKmsSuspend` and `nvKmsResume` skip a lost device before its first hardware call. The retained lost
  object still reaches last-reference cleanup (`FreeDeviceReference` frees on the last reference).
- **Central guard:** `GetPerOpenDev` and `DeviceIdAlreadyPresent` reject `pDevEvo == NULL || gpuLost`, except for
  free/close, which must still work.

### 3.2 nvidia-drm teardown and lifetimes (task T2)

Files: `kernel-open/nvidia-drm/**`, the conftest.

- **Port PR #1690** (base 620.85.02): DRM-managed release of `nv_dev`; `drm_dev_enter`/`drm_dev_exit` reader sections
  around master set/drop, postclose, and the GEM/FB/fence destructors.
- **Teardown sequence on confirmed loss** (T1's KAPI query, or the loss predicate on the device's `pdev`):
  1. Publish a per-device loss flag and wake `flip_event_wq` **before** the stock `drm_dev_unplug()` barrier waits for
     admitted readers (stock `nv_drm_remove` already calls `drm_dev_unplug`). Otherwise a commit sleeping in the flip
     wait inside a reader section would hold up the barrier.
  2. A woken commit or flip exits or cancels safely. The wait predicate includes the loss flag or
     `drm_dev_is_unplugged()`.
  3. Drain asynchronous callbacks (plane fence, PRIME, semaphore surface) before mode-object cleanup and before the
     KAPI device is freed.
  4. Skip `drm_atomic_helper_shutdown` and `releaseOwnership`/console restore **on loss only**.
  5. Host-side cleanups (`iounmap`, `vunmap`/PRIME unmap, LUT surface pool) still run. A comment names who owns each
     one when KAPI access is denied.
- Orderly shutdown and ownership release stay as stock. Kernels without `drm_dev_enter` get a defined reader
  exclusion through a conftest fallback.
- **#1569:** `master_drop` with NULL private or KAPI state must not dereference it, on both the `fbdev=0` and the
  `fbdev=1` path. Same for `master_set`.
- **Late callbacks:** guard `__nv_drm_plane_fence_cb`, PRIME vmap/vunmap and the semaphore-surface re-reads.

### 3.3 nvidia.ko removal for all GPUs (task T3)

Files: `kernel-open/nvidia/**`, `nv-linux.h`, `nv-proto.h`, optionally one named helper in `osapi.c`.

- **Generation policy:** while an older removed *generation* of a device still holds references, a new probe with the
  same key (`gpu_id` or UUID) returns **`-EPROBE_DEFER`**, and the driver core retries later. This is logged. It
  prevents an old late `put` from decrementing the new device (M3).
- The removed generation's `pci_dev` is pinned (`get_device`) until its last reference. Comments name which state
  survives detachment, who releases it, and which paths are valid after detachment.
- **Bounded wait:** on confirmed loss with `usage_count != 0`, wait at most **30 s** (internal and external alike),
  then continue the removal with the old generation tracked as above. A deadline controls the waiting; it does not
  permit freeing anything still in use.
- Non-lost devices keep the stock behaviour, including the existing external-GPU exception.
- Do not touch `nv_system_pm_lock` (no added or deleted lines), `nvidia_ctl_open`, or `intr.c`.
- **Load-time marker:** `/proc/driver/nvidia/gpus/<bdf>/information` gains exactly the line
  `Surprise-removal patch: 1`. The boot check uses it to detect an unpatched module
  ([`CONTEXT.md`](CONTEXT.md#packaging-plan)).
- Open point for review and test: deferred probes are retried when the driver core triggers a retry (for example
  after another device binds). Whether a deferred replug is retried promptly once the old references drain, or needs
  an explicit trigger, must be checked on hardware. **[inference]**

## 4. Patch 0002 (commit A): eGPU classification (task T4)

Files: `kernel-open/conftest.sh`, `kernel-open/nvidia/nvidia.Kbuild`, `kernel-open/nvidia/nv-pci.c`,
`kernel-open/nvidia/nv-procfs.c`, both copies of `nv.h` (struct layout identical if a field is added),
`src/nvidia/arch/nvalloc/unix/src/osinit.c`, `src/nvidia/interface/nvrm_registry.h`.

- **Conftest:** a declaration-checked *function-call* test for `pci_is_thunderbolt_attached()`. Not `offsetof` on the
  `is_thunderbolt` bit-field (that is why #981's detector never worked). A build where the symbol is absent still
  compiles, with the feature off.
- **Cache at probe:** `tbt = pci_is_thunderbolt_attached(pdev)` in PCI probe, because `RmCheckForExternalGpu` runs
  later, at RM adapter init.
- **Decision in `RmCheckForExternalGpu`:** keep the stock GSP check. `final = override if set, else (gsp || tbt)`. The
  final verdict feeds the existing RM external policy (`PDB_PROP_GPU_IS_EXTERNAL_GPU` / `nv->is_external_gpu`).
- **Log once per device generation:** `<bdf>: external gsp=<0|1> tbt=<0|1> override=<auto|0|1> -> <0|1>`, with no
  other identifiers.
- **Override:** registry key `RmForceExternalGpu`, set per device through `NVreg_RegistryDwordsPerDevice`.
- **procfs:** `External GPU: Yes|No|Unknown` in `/proc/driver/nvidia/gpus/<bdf>/information`. `Unknown` before RM
  adapter init.

### 4.1 Verdict table

Override values:

| `RmForceExternalGpu` | Meaning |
|---|---|
| absent or 0 | auto: use `gsp || tbt` |
| 1 | force external |
| 2 | force internal |
| any other value | auto, plus one warning in the log |

Full table (`gsp` = stock GSP verdict, `tbt` = kernel Thunderbolt topology):

| Override | gsp | tbt | Final | Logged `override=` |
|---|---|---|---|---|
| auto (absent/0) | 0 | 0 | **0** (internal) | `auto` |
| auto | 0 | 1 | **1** | `auto` |
| auto | 1 | 0 | **1** | `auto` |
| auto | 1 | 1 | **1** | `auto` |
| 1 | any | any | **1** | `1` |
| 2 | any | any | **0** | `0` |
| other (e.g. 3) | 0 | 0 | **0** | `auto` (+ warning) |
| other | at least one is 1 | | **1** | `auto` (+ warning) |

Expected on the test laptop with no override **[inference]**:
- eGPU 03:00.0: `tbt=1` (its parent bridge carries the Intel Thunderbolt VSEC), `gsp` unknown → **external**.
- Internal GPU 64:00.0: `gsp=0`, `tbt=0` → **internal**, so its stock power management and removal policy stay
  unchanged. This is the regression check.

The `override=` column assumes the log prints the forced *verdict* (so key value 2 logs as `override=0`), which is how
the specification's `override=<auto|0|1>` reads. Check the code for the exact format.

The unit test for this table is `tests/T4/run.sh` (a userspace copy of the decision function).

## 5. Map: review finding → design rule → task

| Finding | Rule | Task |
|---|---|---|
| Endless `nvEvoMakeRoom` loop under `nvkms_lock` | Loss notification before `nvidia_modeset_remove`; restore/head shutdown skipped on loss; reservations fail on a lost device | T1 |
| B1 push-buffer overrun | A failed reservation writes nothing and propagates failure | T1 |
| B2 global client freed | Global client only in stock init/unload; per-device teardown only | T1 |
| M1 suspend/resume on lost device | PM loops skip lost devices | T1 |
| `GetPerOpenDev` holes | Central guard, free/close exempt | T1 |
| M2 in-flight commits, flip wait | Loss flag + wake before `drm_dev_unplug`; wait predicate includes loss | T2 |
| #1569 master drop | NULL-safe master set/drop on both fbdev paths | T2 |
| Late fence/PRIME/semsurf callbacks | Reader sections, drain before free | T2 |
| M3 external-only tracking, stale keyed puts | Tracking for all GPUs; same-key probe deferred while old refs drain; `pci_dev` pinned | T3 |
| Stock unbounded usage-count wait | 30 s bound on confirmed loss only | T3 |
| Unpatched module goes unnoticed | `Surprise-removal patch: 1` in procfs | T3 |
| #981 detector dead, timeouts leak | Function-call conftest; classification only | T4 |
| Classification unknown | `External GPU:` in procfs + one log line per probe | T4 |

## 6. Deliberately not included

- PR #1688 (RM fast-fail after loss; stops log storms). Useful, separate, deferred.
- UVM guards. Only needed if CUDA work runs on the eGPU at the moment of loss; must use the permanent-failure test,
  not `pci_channel_offline()`.
- Anything from #981's stability part (timeouts, yields, busy-wait, BAR retry).
- PCIe Gen4 link stability. Separate investigation.
- Automatic reset or surprise unbind. The patches react to a removal; they never cause one.
