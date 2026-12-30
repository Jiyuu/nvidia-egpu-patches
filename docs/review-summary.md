# Committee reviews: PR #985 and PR #981

Before writing any code, two third-party patch sets were reviewed by a committee of three AI reviewers on different
model families (Gemini through Antigravity, GPT through the Codex CLI, Claude Opus), chaired by a fourth session. Each
review had two rounds: round 1 blind, round 2 cross-checking the other reviewers' claims in the code. Nothing was
built or run during the reviews. The raw reviews are not published here; this is a summary.

Both reviews took place on 2026-12-30.

**Which tree the line numbers refer to.**
- **"P"** = pristine 620.85.02 (what our patches apply to). Verified for this summary.
- **"T"** = 620.85.02 with the AUR `nvidia-open-egpu-dkms` 620.85.02-2 patch 160 applied (the packaged form of PR #985).
  Lines added by patch 160 exist only there. These numbers are copied from the reviews.

## 1. Review 1: PR #985 / AUR patch 160 ("Thunderbolt eGPU better hot-unplug support")

### Verdict (unanimous)
- **Do not install AUR patch 160 as-is.**
- It does fix the freeze itself: the removal path skips the console restore and the `nvEvoMakeRoom` loop, so
  `nvkms_lock` is released.
- But it has blockers (below), it is a substantive rebase rather than a mechanical one, and it brings unrelated
  behaviour changes. Write a fresh, small patch instead.
- Skip the AUR hotplug script and udev rule. The packaged modprobe blacklist is driver-wide (it would break the
  internal GPU at boot), and the script SIGKILLs GPU clients.
- Exclude AUR extras 180, 190, 200, 210 (BAR1 mapping and ReBAR changes for problems we have not seen).

Size, measured by the reviewers with a script: AUR 160 is 77 files, +1868/−254. PR #985 head is 67 files, +1527/−166.
Ten files exist only in AUR 160 (eight of them in RM). By component: nvkms 19 files +557/−38, RM 30 files +511/−98,
nvidia.ko Linux glue 8 files +357/−61, nvidia-drm 8 files +261/−22, UVM 12 files +182/−35.

### Confirmed blockers

| ID | Problem | Where | Status |
|---|---|---|---|
| **B1** | **Push-buffer overrun.** Patch 160 adds early exits to `nvEvoMakeRoom` (GPU lost, GET = 0xFFFFFFFF, five 5 s timeouts) that return without making room. The caller `nvDmaSetStartEvoMethod` still writes the method header and subtracts the reservation from `fifo_free_count`. The unsigned count wraps, later room checks are skipped, and `pb.buffer++` runs past the 4 KiB system-memory push buffer into kernel memory. Can also hit the healthy internal GPU after a 25 s stall or one transient all-ones read. | P `nvkms-dma.h:161-187` (MakeRoom call 179, decrement 187); T `nvkms-dma.c:151-153, 172-176, 224-229`; buffer size P `nvkms-types.h:78`. Also: T `nvkms-console-restore.c:770-773` jumps on loss straight into `nvShutDownApiHeads` (979-984), driving a modeset into the overrun; T `nvkms-dma.c:274-275` dereferences `core` before its NULL check at 289. | Unanimous blocker after round 2. |
| **B2** | **Replug frees the shared RM client.** On a replug that matches a stale lost device, `AllocDevice` calls `nvReinitializeGlobalClientAfterGpuLost()`, which frees `nvEvoGlobal.clientHandle`. Every GPU's nvkms objects live under that one client, so this tears down the healthy internal GPU's display objects. | T `nvkms.c:1340-1371`, `6323-6355`; per-device allocation under the global client T `nvkms-rm.c:4500-4504`; global client allocation P `nvkms.c:6235-6281`. | Unanimous blocker. Whether *every* replug reaches it is uncertain (the RM group slot is likely reused, T `gpu_mgr.c:3214-3221`). |
| **M1** | **Suspend/resume walk the lost device.** The lost `pDevEvo` stays in the device list. `nvKmsSuspend`/`nvKmsResume` walk all devices with no loss check and call head shutdown, which can push methods (→ B1) when the eGPU had active heads. | P `nvkms.c:6819` (`nvKmsSuspend`), `6856` (`nvKmsResume`); T `6937-6996`; T `FreeDeviceReference` loss branch never drops `allocRefCnt` (`nvkms.c:1585-1604`). | Confirmed by all three. Reachable as "dock drops with a monitor on it, then lid closed". |
| **M2** | **In-flight compositor commits.** The surprise branch of `nv_drm_dev_unload` frees the KAPI device and runs `drm_mode_config_cleanup` without taking modeset locks or a DRM unplug barrier. A KWin commit can still use `nv_dev->pDevice`; a flip waiter sleeping on `list_empty(&nv_crtc->flip_list)` is not released by `wake_up_all`, and the CRTC can be freed under it. | T `nvidia-drm-drv.c:1065-1098`; T `nvidia-drm-modeset.c:506` (commit), `930-943` (flip wait). | Confirmed by all three. Blocker for the "eGPU is KWin primary" case. |
| **#1569** | **NULL dereference on master drop** after removal. `nv_drm_master_drop` has no guard; with `hasFramebufferConsole == false` it calls `releaseOwnership(NULL)`, and KAPI `ReleaseOwnership` dereferences `device` at once. | P `nvidia-drm-drv.c:1189` (`nv_drm_master_drop`), P `nvkms-kapi.c:995` (`ReleaseOwnership`); T `nvidia-drm-drv.c:1241-1283`, T `nvkms-kapi.c:1067-1079`. Same pattern for `grabOwnership(NULL)` via `__nv_drm_master_set` (P `nvidia-drm-drv.c:1103`). | Unfixed by patch 160. Severity on our `fbdev=1` setup is split (section 3); fix it either way. |
| **Late callbacks** | **Post-removal use of freed KAPI state** from asynchronous paths: the plane in-fence callback `__nv_drm_plane_fence_cb` signals a display semaphore through `nv_dev->pDevice` (dma-fence callback context); PRIME `vunmap` passes a NULL or stale device to the GC6 refcount; semaphore-surface paths re-read `pDevice` after their entry guard; PRIME/semsurf contexts are freed without unregistering NVKMS callbacks. Also: lockless `READ_ONCE(pDevice)` checks with no exclusion against `nvKmsKapiFree`. | P `nvidia-drm-modeset.c:168` (fence callback, registered at 291); T `nvidia-drm-modeset.c:166-180` → T `nvkms-kapi-notifiers.c:300-318`; T `nvidia-drm-gem-nvkms-memory.c:344-363` → T `nvkms-kapi.c:2113-2125`; T `nvidia-drm-fence.c:990, 1074, 1131`, `225-232`, `1161-1172`; T `nvidia-drm-drv.c:1086-1094`. | Confirmed by all three. |
| **M3** | **Removal tracking only for external GPUs.** Patch 160 bounds the usage-count wait (10 × 500 ms external, 120 × 500 ms otherwise) but pins the `pci_dev` and tracks late puts only when `is_external_gpu`. A non-external GPU forced out after 60 s leaks its state, and a later keyed put can decrement a *replugged* device with the same key. | T `nv-pci.c:1715-1716`, `1726-1804`; T `nv.c:1257-1322`. | Confirmed by all three. Our internal GPU is non-external, so this matters for the internal drops. |

### Other confirmed problems in patch 160 (not taken)
- **`nv_system_pm_lock` bypass** in deferred close. The premise in its comment is false: nothing in the removal path
  holds that lock; only system suspend does. The bypass removes exclusion during suspend. T `nv.c:2476-2510`,
  `2540-2574`; writer at T `nv.c:5339-5355`.
- **`intr.c` writes `PDB_PROP_GPU_IS_LOST`** on an all-ones `PMC_BOOT_0` read with no device filter. T `intr.c:146-164`,
  `1663-1678`. Severity split (major vs minor); no benefit either way. Dropped.
- **Unguarded `GetPerOpenDev` ioctls** after `pDevEvo` invalidation. Count split (33 or 34 of 41 call sites vs
  "overstated"); all agree the fix is a central guard that also rejects "lost but not NULL". T `nvkms.c:270` and callers.
- **UVM**: patch 160 uses `pci_channel_offline()`, which is also true for a *frozen* (recovering) AER channel, so
  transient AER would be treated as loss. T `uvm_gpu_isr.c:67-80`, `uvm_gpu_semaphore.c:853-875`.
- **GEM early return skips `iounmap`/`vunmap`** (leak), T `nvidia-drm-gem-nvkms-memory.c:52-56`.
- **`DeviceIdAlreadyPresent`** dereferences `pDevEvo` without a NULL check after invalidation, T `nvkms.c:245-261`.

### Recommended path (adopted)
A fresh patch on pristine 620.85.02, about 520-860 changed lines (Codex), 650-750 (AGY), "a subset of 160's nvkms +
drm + glue hunks plus fixes" (Opus):
1. nvkms fail-fast for a lost GPU, with explicit failure propagation so a failed submission writes nothing (fixes B1).
2. No global-client reinit on replug; free only the lost device's own objects (fixes B2).
3. DRM loss-specific teardown with #1690-style lifetimes: DRM-managed release, `drm_dev_enter/exit` around readers,
   late callbacks and master drop (fixes M2, #1569, late callbacks).
4. Lost devices skipped in suspend/resume (fixes M1).
5. Linux removal tracking with a bounded usage-count wait, for every GPU (fixes M3).
6. Procfs reporting of the external flag (AUR 220), and a per-device override only if needed.
- Optional: PR #1688 (RM log storms). Deferred: RM and UVM guards, PM-lock change, `intr.c` change.

## 2. Review 2 ("item 3"): PR #981 and how classification fits with the removal fix

PR #981 adds Thunderbolt detection to mark a GPU external, plus GSP timeout and polling changes.

### Verdict (unanimous)
- **Do not port #981.** Replace it with a small, classification-only commit **A** (our patch 0002).
- Drop #981's stability changes. They are orthogonal to the 12-30 freeze and to the Gen4 drops:
  - 4× GSP RPC timeouts (6→24 s graphics, 45→180 s compute). They apply before the external flag is set and leak into
    global thread-state timeouts, so they can hit the internal GPU (P `thread_state.c:1148-1176`).
  - Polling "yields": un-gated 1-jiffy sleeps on both GPUs.
  - A ~1 s busy-wait retry on GPU loss, partly in hard-IRQ context. There `nv_delay_us` refuses delays above 20 ms
    (P `kernel-open/common/inc/nv-time.h:37,81-89`), so the backoff really waits about 31 ms while its log claims 1023 ms.
  - A BAR retry that rechecks cached resources.
- **#981's detector cannot work as written.** Its conftest uses `offsetof(struct pci_dev, is_thunderbolt)` on a
  bit-field (`include/linux/pci.h:493`), which C forbids, so the feature test always fails and the detector compiles
  out. The conftest hunk also lands in the wrong place on 620.85.02. Several hunks misapply.

### Detection design for commit A
- **Measured:** bridge 02:00.0 (8086:5786), the GPU's parent, carries the Intel Thunderbolt VSEC (ID 0x1234, twice).
- **Code:** Linux sets `pdev->is_thunderbolt` when it finds that VSEC (`set_pcie_thunderbolt()` in
  `drivers/pci/probe.c`, cited by Codex for v7.4 at 1600-1608). `pci_is_thunderbolt_attached()` is a `static inline`
  in `include/linux/pci.h:2914-2926` (7.4 headers) that checks the device and each upstream bridge. No export needed.
- **Inference:** it will return true for the eGPU and false for the internal GPU (whose parent is AMD root port 00:03.1
  with no Thunderbolt ancestor). A log line confirms it on the first boot.
- Keep the stock GSP check (`RmCheckForExternalGpu`, P `osinit.c:489`, used at 1348) as a fallback: external if
  either says so.
- Rejected: a "removable + HotPlug" rule. It would false-positive, because the internal GPU's root port 00:03.1 is
  also `HotPlug+ Surprise+`.
- Report the result in `/proc/driver/nvidia/gpus/*/information` (AUR 220 idea).

### Scope of commit B, revised (unanimous)
- B handles **all** surprise removals, independent of classification, gated on `pci_dev_is_disconnected()`
  (7.4 `include/linux/pci.h:2748`). Orderly unbind and transient AER recovery keep the stock behaviour.
- Reason: all internal-GPU drops go through pciehp "Link Down" + "Card not present" → Xid 79, and show the same hang
  (see [`findings.md`](findings.md#5-the-same-signature-on-the-internal-gpu-drops)).
- Caveat (Codex): an Xid-only event with no pciehp removal never enters this path.

### Commit order
- **B first** (or together with A). **Never A alone**: marking the eGPU external skips the stock usage-count wait,
  which without B's lifetime handling exposes the stock post-removal use-after-free paths.

## 3. Split opinions and how they were settled

| Topic | Positions | Settled as |
|---|---|---|
| #1569 on `fbdev=1` | Opus: with `fbdev=1` the direct NULL call is not taken; found no crash on our config. AGY: crashes regardless. Codex: the NULL path exists without fbdev ownership, and the fbdev path still lacks cleanup exclusion. | Fix both paths (`fbdev=0` and `=1`); test both. |
| What to do on an all-ones read or timeout | AGY: latch `gpuLost` on any such event. Opus: latch and reset the push-buffer pointer and count. Codex: refuted both; one inaccessible read is not proof of loss, and resetting the ring can overwrite live contents. | An all-ones read **aborts the current submission only**. The irreversible loss flag is set only by the PCI loss predicate or the removal notification. A healthy-but-slow GPU keeps stock waiting. See [`design.md`](design.md). |
| AUR 170 (force external, per device) | Opus, AGY: needed, because 160's tracking is external-only. Codex: only if native detection fails. | Moot for B (tracking covers all GPUs). For A: an override key with auto / force on / force off, inert by default. |
| AUR 200 (ReBAR failure non-fatal) | AGY: take it. Opus: unsafe (keeps probing with unassigned BARs, P `nv-pci.c:556-557`). Codex: only for a seen failure. | Excluded. |
| `intr.c` loss write | AGY: major. Opus: minor (RM's register-read sanity check already marks loss). | Dropped. |
| Size of the fresh patch | 520-860 (Codex), 650-750 (AGY), unmeasured (Opus). | Not a target; the code is authoritative. |
| Override ordering in A | Opus: override first (force on/off), then Thunderbolt, then GSP. Codex: no override needed for this dock. | Override first, values 0/1/2; any other value = auto + warning. |

## 4. Why we wrote our own patch

1. **Correctness.** AUR 160 carries confirmed memory-safety blockers (B1, B2, M1, M2, #1569, late callbacks, M3).
   Fixing them in place touches most of its hunks anyway.
2. **Healthy behaviour must not change.** 160 changes paths on healthy systems: the PM-lock bypass, `nvidia_ctl_open`
   gating, the unscoped `intr.c` write, Xid suppression, RTD3 policy and UVM treatment of transient AER. Our rule: every
   new path is gated on confirmed physical loss of *that* device.
3. **Better bases exist.** PR #1690 already solves the nvidia-drm lifetime cleanly (DRM-managed release,
   `drm_dev_enter/exit`); PR #1688 targets the RM log storm without setting loss flags in `intr.c`.
4. **Portability.** A small patch at a few choke points is easier to carry to the next driver drop and to review
   again. See [`CONTEXT.md`](CONTEXT.md#porting-to-a-new-driver-version).
5. **The internal GPU.** 160's tracking is external-only; our most frequent failure is the internal GPU.

Credits: the design reuses ideas and some code from PR #985 (bdandy), PR #1690 and PR #1688 (PM-yanmao), PR #984 and
PR #981 (roger-pmta).
