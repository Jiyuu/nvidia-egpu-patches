# Findings: why a surprise-removed NVIDIA GPU hangs the display stack

Driver: NVIDIA open GPU kernel modules **620.85.02**. All file:line references are for that tag unless marked.
Evidence files are in [`evidence/`](evidence/); how they were made is in [`evidence/README.md`](evidence/README.md).

**Labels used on every claim:**
- **[measured]**: read from a log, a stack dump or a tool on the test laptop. The evidence file is named.
- **[code]**: read in the driver or kernel source at the cited lines.
- **[inference]**: follows from the above but was not observed directly. Treat it as a hypothesis.
- **[upstream]**: a third-party report on GitHub, read on 2026-12-30.

Hardware: the test laptop (AMD Strix Point, USB4) with an internal RTX 5070 Ti Laptop GPU (64:00.0) and an RTX 5090
Laptop GPU in a USB4 eGPU dock (Intel JHL9480 Barlow Ridge) at 03:00.0. Full topology: [`evidence/README.md`](evidence/README.md#hardware-names-used-in-the-docs).

## 1. Summary

1. When a GPU disappears from PCIe, the kernel's pciehp thread calls the NVIDIA driver's remove path. That path
   tears down the display on the dead GPU and ends in `nvEvoMakeRoom()`, a `while (1)` loop that waits for the GPU to
   consume commands. A dead GPU never does. The loop only logs "Error while waiting for GPU progress" every 5 s.
   **[code + measured]**
2. The looping thread holds the single global nvidia-modeset lock (`nvkms_lock`) and the PCI rescan/remove lock. Every
   other user of nvidia-modeset blocks: the compositor, clients closing their files, and the outputs of the *other*,
   healthy NVIDIA GPU. The slot never re-enumerates. Only a reboot recovers. **[code + measured]**
3. The historical signature table covers 9 GPU drops: 7 internal (2026-08-24 to 2026-12-09, drivers 610.43.03 to
   620.73.04) and 2 eGPU removals (2026-11-11, 2026-12-30). A further stock-driver dock-power loss on 12-31 reproduced
   the loop; it is documented separately below, not folded into that table. **[measured,
   `evidence/drop-signatures-summary.txt`, `evidence/incident-2026-12-31-kernel.log`]**
4. No stock module parameter or registry key avoids it, and the inspected 621.73.07 sources do not change this code.
   **[code]** The upstream status below is the historical 2026-12-30 snapshot, not a later status check. **[upstream]**
5. A read-only RM query on 12-31 returned **NOT external** for the RTX 5090 behind Barlow Ridge bridge 8086:5786,
   with all displayed statuses zero and no positive control. Final commit A reports topology separately and leaves
   this policy unchanged. **[measured + code; `evidence/egpu-classification-2026-12-31.txt`]**

## 2. The 2026-12-30 incident

The eGPU dock lost power briefly (the user's report) **[measured: user]**. The USB4 tunnel dropped, pciehp removed the
GPU, the driver logged Xid 79, and the desktop froze for good.

Timeline, from [`evidence/incident-2026-12-30-timeline.txt`](evidence/incident-2026-12-30-timeline.txt) **[measured]**:

| Event | Time | Offset from Link Down (s) |
|---|---|---|
| thunderbolt retimer disconnected | 09:45:58.752529 | -0.014 |
| pciehp `Slot(0): Link Down` on 00:01.1 | 09:45:58.766372 | +0.000 |
| pciehp `Card not present` | 09:45:58.767176 | +0.001 |
| thunderbolt device disconnected | 09:45:58.767405 | +0.001 |
| `Xid (PCI:0000:03:00): 79, GPU has fallen off the bus` | 09:45:58.852850 | +0.086 |
| nvidia-drm "Removing device" | 09:45:59.211980 | +0.446 |
| nvidia-drm "Unloading driver" | 09:45:59.276434 | +0.510 |
| dock re-authorized by thunderbolt ("new device found") | 09:46:01.621691 | +2.855 |
| first "Error while waiting for GPU progress" | 09:46:04.285779 | +5.519 |
| first hung-task report | 09:52:16.344709 | +377.578 |
| pciehp `Card present` / `Link Up` on 00:01.1 | not found until end of boot | - |
| end of boot (sysrq emergency sync, reboot) | 19:10:54.812694 | +33896.046 |

What else the logs show:
- **Dock vs. GPU order.** The retimer (-0.014 s), the pciehp link (0.000 s) and the thunderbolt device (+0.001 s)
  all went down before Xid 79 (+0.086 s), and the dock's USB disconnect lines come before the first NVRM line in the
  log. So the dock or link went first; the GPU did not fail on its own. **[measured, timeline and kernel log]** The
  cause of the power loss is outside the scope of this repo.
- **The tunnel came back, PCIe did not.** Thunderbolt re-authorized the dock after 2.855 s and its USB hubs
  re-enumerated, but the PCIe slot 00:01.1 never logged `Card present` or `Link Up` again in that boot.
  **[measured, timeline and `evidence/incident-2026-12-30-kernel.log`]**
- **The loop.** `nvidia-modeset: ERROR: GPU:1: Error while waiting for GPU progress: 0x0000ca7d:0 2:0:4048:4036`,
  6779 times from 09:46:04 to 19:10:54, with a median interval of 5 s. **[measured, `evidence/drop-signatures.tsv`,
  row -1]** In the excerpt window alone there are 78 of these lines and 1240 `rpcSendMessage failed` lines (RM calls to
  the GSP of the dead GPU, failing fast with status 0xf = GPU lost). **[measured, kernel log header]**
- **The hung task** (09:52:16, kept whole in the kernel log excerpt) **[measured]**:
  - `steamwebhelper` is in state D in `nvkms_close` → `down()`, while exiting.
  - The kernel names the holder: `blocked on a semaphore likely last held by task irq/34-pciehp:206`.
  - The holder is `state:R running task`. Its stack (all frames marked `?`, so they come from a stack scan and are not
    guaranteed) reads, bottom to top: `pciehp_ist` → `pciehp_handle_presence_or_link_change` → `pciehp_disable_slot`
    → `pciehp_unconfigure_device` → `pci_stop_and_remove_bus_device` → `pci_device_remove` → `nv_pci_remove` →
    `nv_pci_remove_helper` → `nv_drm_remove` → `nv_drm_dev_unload` → `ReleaseOwnership` (KAPI) →
    `nvkms_ioctl_from_kapi` → `nvKmsIoctl` → `ReleaseOwnership` → `RestoreConsole` → `nvEvoRestoreConsole` →
    `nvShutDownApiHeads` → `ApplyModeSetConfig` → `nvSetDispModeEvo` → `nvRmSetGc6Allowed` → `EvoInitChannelC9` →
    `InitTaps5ScalerCoefficientsC9` → `nvEvoMakeRoom` → `schedule`.
- **The compositor.** KWin had the eGPU as its primary GPU. At 09:45:59 it logged `Primary GPU /dev/dri/renderD130 was
  removed`. Its next lines are a touchpad message at 11:53:25 and an environment-variables line at 15:25:09.
  **[measured, `evidence/incident-2026-12-30-compositor.txt`]** The desktop showed no picture and did not respond until
  the reboot. **[measured: user]** That KWin was blocked on `nvkms_lock` on this day is **[inference]**: no KWin stack
  was captured. The direct stack evidence for a blocked compositor comes from the internal-GPU drops (section 5).
- **Side noise.** Two `WARNING: nvidia/nv.c:5573 at nvidia_dev_put` traces (`rm_set_external_kernel_client_count ...
  != NV_OK`) as a client exited. RM assertion floods (`mmuWalkUnmap`, `kgmmuInvalidateTlb_GM107`, `GspRmFree failed`)
  as clients freed memory on the lost GPU. These fail fast and are not the hang. **[measured + inference]**
- About 15 desktop processes held `/dev/nvidia1` (the eGPU) at the time. **[measured with fuser during the incident;
  the raw output is not kept in this repo]**

### 2.1 The second dock-power-loss incident: 2026-12-31, 14:00 local

The dock lost power again with **stock 620.85.02** loaded. This is separate from both the 12-30 incident and the
earlier planned live unplug. **[measured: user + local raw logs]** Sanitized evidence:
[`kernel excerpt`](evidence/incident-2026-12-31-kernel.log) and
[`timeline/process snapshot`](evidence/incident-2026-12-31-timeline.txt).

| Event | Local time | Offset from Link Down (s) |
|---|---|---|
| pciehp Link Down / Card not present on 00:01.1; Thunderbolt disconnect | 14:00:24 | +0 |
| Xid 79 on 03:00; nvidia-drm removing/unloading | 14:00:24 | +0 |
| KWin: `Primary GPU /dev/dri/renderD130 was removed` | 14:00:24 | +0 |
| Thunderbolt: dock found again | 14:00:25 | +1 |
| First GPU-progress error | 14:00:29 | +5 |
| Last GPU-progress error in saved capture | 14:30:09 | +1785 |

Times have one-second resolution. The saved capture contains **357** “Error while waiting for GPU progress” lines,
with a **5 s median interval**, all showing `0x0000ca7d:0 2:0:4048:4032`. It contains 355 through 14:29:59 and two
more through 14:30:09; the earlier “357 by 14:29” note was approximate. No later `Card present` / `Link Up` appears
for this slot in the saved capture. **[measured; kernel excerpt and computed timeline]**

The process snapshot shows `irq/34-pciehp` runnable (`R`, 2.5% CPU), and KWin still alive; the user reported that KWin
survived. **[measured]** The same error signature identifies the `nvEvoMakeRoom` loop in the source. This capture has
no new stack dump, so its exact stack/lock ownership is inferred from that signature and the 12-30 evidence.
**[code + inference]** The dock returned at the Thunderbolt level after one second, PCIe did not re-enumerate and a
reboot was required. **[measured: logs + user]** KWin survival did not imply that GPU removal had completed.

### 2.2 Stock external-GPU measurement (2026-12-31)

[`egpu_query.c`](../scripts/egpu-query/egpu_query.c) reads
`NV2080_CTRL_GPU_INFO_INDEX_SURPRISE_REMOVAL_POSSIBLE`, the RM external property. On the stock driver it returned
`NO` for both 03:00.0 (RTX 5090 behind Barlow Ridge TB5 bridge 8086:5786) and 64:00.0 (internal GPU), with successful
displayed allocation/control statuses. **[measured; sanitized
output](evidence/egpu-classification-2026-12-31.txt)** There was **no positive control**, so the tool has not been
validated on a known stock-approved eGPU. Build/run and interpretation limits are in the
[query guide](../scripts/egpu-query/README.md).

In final A, `stock || thunderbolt` feeds only the notice and `External GPU:` report. `External GPU policy:` reflects
the unchanged stock policy. The larger A's tracked orderly removal and `RmForceExternalGpu` override were dropped;
neither is a remedy supplied by the exported patches. **[code; commit A message/diff]**

## 3. The call chain and the endless loop

In order. File:line for 620.85.02; the quoted ranges are in [`evidence/source-excerpts.txt`](evidence/source-excerpts.txt).

1. **pciehp** (Linux `drivers/pci/hotplug/pciehp_pci.c`, `pciehp_unconfigure_device`, lines 95-125 of the master copy
   read on 2026-12-30). With `presence == false` ("Card not present") it first marks every device below the slot
   disconnected (`pci_walk_bus(parent, pci_dev_set_disconnected, NULL)`, lines 104-105). Then it takes
   `pci_lock_rescan_remove()` (line 107) and removes each device, which calls the bound driver's `.remove`. **[code,
   Linux master]** The 7.4 hung-task stack shows the same functions. **[measured]**
2. **`nv_pci_remove` → `nv_pci_remove_helper`** (`kernel-open/nvidia/nv-pci.c:1638`, call at 1857). The helper calls
   `nvidia_modeset_remove(nv->gpu_id)` at **nv-pci.c:1693**. That is before the usage-count logic (1698-1765) and
   before `rm_check_for_gpu_surprise_removal` (1768). Nothing checks whether the device is still present. **[code]**
3. **`nvkms_remove`** (`kernel-open/nvidia-modeset/nvidia-modeset-linux.c:891-898`) → `nvKmsKapiRemove` → nvidia-drm
   `nv_drm_remove` (`kernel-open/nvidia-drm/nvidia-drm-drv.c:2397-2406`): `drm_dev_unplug`, then `nv_drm_dev_destroy`
   → `nv_drm_dev_unload`. NVIDIA's own comment in `nvkms_remove`: **[code]**

   ```c
   // Eventually, this function should also terminate all NVKMS clients and
   // free the NVDevEvoRec. Until that is implemented, all NVKMS clients must
   // be closed before a device is removed.
   ```
4. **`nv_drm_dev_unload`** (`nvidia-drm-drv.c:1037`). With the fbdev console (`hasFramebufferConsole`, the default
   `fbdev=1`) it runs `drm_atomic_helper_shutdown(dev)` and `nvKms->releaseOwnership()` (**1052-1054**), then
   `drm_mode_config_cleanup` (1085) and `nvKms->freeDevice` (1100). **[code]**
5. **Every KAPI call takes the global lock.** `nvkms_ioctl_from_kapi` → `nvkms_ioctl_common`
   (`nvidia-modeset-linux.c:1561-1590`) does `down(&nvkms_lock)` (declared at 553) around the whole call. **[code]**
6. **Console restore commits a modeset.** `ReleaseOwnership` → `RestoreConsole` → `nvEvoRestoreConsole`. There is no
   console surface (nvidia-drm freed it at probe), so it goes to `done` (`nvkms-console-restore.c:800`, "No console
   surface to restore") and calls `nvShutDownApiHeads` (975). That always commits a modeset. **[code]**
7. **The modeset pushes methods.** `nvSetDispModeEvo` calls `nvRmSetGc6Allowed(pDevEvo, FALSE)`
   (`nvkms-modeset.c:4371`). When GC6 was allowed, that re-initializes the core channel:
   `pDevEvo->hal->InitChannel(pDevEvo, pDevEvo->core)` (`nvkms-rm.c:5119`) = `EvoInitChannelC9`, which pushes methods
   and needs room in the push buffer → `nvEvoMakeRoom`. **[code]** The hung-task frame `nvRmSetGc6Allowed+0xde` fits
   this step. **[measured]**
8. **`nvEvoMakeRoom` never returns** (`src/nvidia-modeset/src/nvkms-dma.c:95-164`). **[code]**

   ```c
   void nvEvoMakeRoom(NVEvoChannelPtr pChannel, NvU32 count)
   {
       ...
       const NvU64 timeout = 5000000; /* 5 seconds */
       ...
       while (1) {                                           /* line 113 */
           getOffset = EvoCoreReadGet(push_buffer);          /* GET read from the GPU's BAR */
           ...
           if (push_buffer->fifo_free_count > count) {
               break;                                        /* the only exit */
           }

           /*
            * If we have been waiting too long, print an error message.  There
            * isn't much we can do as currently structured, so just reset
            * startTime.
            */
           if (nvExceedsTimeoutUSec(push_buffer->pDevEvo, &startTime, timeout)) {
               nvEvoLogDev(push_buffer->pDevEvo, EVO_LOG_ERROR,
                   "Error while waiting for GPU progress: "
                   "0x%08x:%d %d:%d:%d:%d",
                   pChannel->hwclass, pChannel->instance,
                   count, push_buffer->fifo_free_count, getOffset, putOffset);
               startTime = 0;
           }

           nvkms_yield();                                    /* = schedule(), so the thread stays in state R */
      }
   }
   ```

   - The only exit is "enough free space". On timeout it logs and resets the timer. It never checks for a lost GPU.
     **[code]**
   - `nvkms_yield()` is `schedule()` (`nvidia-modeset-linux.c:785-788`), so the thread is runnable, not sleeping.
     That is why the holder shows `state:R`. **[code + measured]**
   - The logged values decode as `hwclass 0xca7d, instance 0, count 2, free 0, GET 4048, PUT 4036`. **[code: format
     string + measured]**
   - `offset_max` = 4096 - 48 = 4048 (`nvkms-types.h:78-79`, `nvkms-rm.c:3039-3040`). A GET above `offset_max` is
     clamped to `offset_max` (`nvkms-dma.c:134-135`). So the logged GET 4048 is the clamp value, and the raw read was
     above 4048. **[code, `evidence/offset-max.txt`]** A read of all ones (0xFFFFFFFF) from the removed device is the
     likely raw value. **[inference]**
   - With PUT 4036 and the chase pad, 4036 + 5*4 = 4056 ≥ 4048, so `fifo_free_count = 0` on every pass. The same holds
     for the PUT 4040 seen on other drops (4060 ≥ 4048). **[code, computed by `evidence/tools/offset_max.py`]**
9. **A second unbounded wait** sits in the same file: `EvoCheckNotifier` (`nvkms-dma.c:191-234`) only leaves its
   timeout path when `put_offset == EvoCoreReadGet(p)` (line 223). A dead GPU never satisfies that. **[code]**
10. nvkms, nvidia-modeset and nvidia-drm have no surprise-removal or GPU-lost check at all. RM's
    `NV_FLAG_IN_SURPRISE_REMOVAL` is used only in nvidia.ko entry points. **[code, grep over `src/nvidia-modeset`,
    `kernel-open/nvidia-modeset`, `kernel-open/nvidia-drm`]**

**The next blocker if the loop were gone.** The helper would reach the usage-count wait
(`nv-pci.c:1721-1745`). For a GPU not flagged `is_external_gpu` it sleeps in `os_delay(500)` until every open file of
the device closes, with no bound. It drops the NVIDIA locks while waiting, but pciehp still holds the rescan lock.
**[code]** The 12-31 query returned **not external** for this bridge/GPU, with the caveat above. **[measured]**
Patch 0001 tracks a confirmed-lost generation instead of waiting for every client to close; importer/fence/mmap
publication waits share a 30 s budget, while internal drains can take longer. Patch 0002 makes the reported
classification and stock policy visible without changing them. See [`design.md`](design.md).

## 4. Why the dock never re-enumerated

- The stuck thread is the slot's pciehp IRQ thread (`irq/34-pciehp`), inside `pciehp_unconfigure_device`.
  **[measured, hung-task report]**
- That function took `pci_lock_rescan_remove()` before calling the driver's remove (`pciehp_pci.c:107`). The lock is
  never released while the driver loops. **[code, Linux master]**
- The slot's later "Card present / Link Up" event has to be handled by that same IRQ thread, which never returns.
  Any rescan also needs the rescan lock. So the stale 03:00.0 stays, and the re-authorized tunnel carries no PCIe
  device. **[inference from the code and the stack; consistent with the measured absence of any later pciehp line for
  00:01.1]**

## 5. The same signature on the internal-GPU drops

This section and its totals describe the historical nine-drop dataset; the separate 12-31 capture is not included.
The internal RTX 5070 Ti fell off the bus 7 times in that dataset (root port 00:03.1, pciehp `Slot(0-2): Link
Down` + `Card not present`, then Xid 79 on 64:00). Its cause is a separate open question. But the hang after it is the
same hang. From [`evidence/drop-signatures-summary.txt`](evidence/drop-signatures-summary.txt) **[measured]**:

| Check | Internal (7) | eGPU (2) | All (9) |
|---|---|---|---|
| Xid 79 logged after the drop | 7/7 | 2/2 | 9/9 |
| "waiting for GPU progress" loop present | 7/7 | 2/2 | 9/9 |
| median interval between loop lines = 5 s | 7/7 | 2/2 | 9/9 |
| loop tail is `2:0:4048:<put>` | 7/7 | 2/2 | 9/9 |
| hung-task report names a pciehp IRQ thread as lock holder | 7/7 | 1/2 | 8/9 |
| lock holder in state R | 7/7 | 1/2 | 8/9 |
| `nvEvoMakeRoom` in a hung-task trace | 7/7 | 1/2 | 8/9 |
| blocked tasks sleep in an nvkms entry point | 7/7 | 1/2 | 8/9 |
| slot re-enumerated later in the same boot | 0/7 | 0/2 | 0/9 |

- Drivers seen: 610.43.03, 615.71.09, 615.78.08, 620.70.06, 620.73.04, 620.85.02. Kernels 7.1.5 to 7.4.0. So this is
  not new in 620. **[measured, `drop-signatures-summary.txt`]**
- The one eGPU row without a hung-task report is the 2026-11-11 planned live unplug. That boot ended 46 s after the
  unplug (reboot; column `seconds_drop_to_boot_end`), before the kernel's 120 s hung-task timer. It still logged 5
  loop lines. **[measured, `drop-signatures.tsv` row -53]**
- **The compositor blocked on the nvkms lock, directly observed:**
  - In 3 internal drops the hung task is KWin itself: `kwin_wayland` asleep in `nvkms_ioctl_from_kapi` (boots -91,
    -76) or a KWin thread in `nvkms_close` (boot -86). **[measured, `drop-signatures.tsv`, columns `hung_tasks`,
    `blocked_in`]**
  - On 2026-11-22, a stack dump taken while the system was wedged shows `irq/40-pciehp state=R` (no stack: running) and
    `kwin_wayland` in `nvkms_open_common` → `nvkms_open`, waiting for the lock. The same notes record the
    "GPU-progress error every 5 s" and 64:00.0 "unbound but not removed". **[measured,
    [`evidence/internal-drop-2026-11-22.txt`](evidence/internal-drop-2026-11-22.txt)]**
- The loop ran until the next reboot every time: from 0.01 h to 28.13 h after its first line. 79702 loop lines in
  total across the 9 drops. **[measured, summary]**
- Consequence for the design: a fix limited to external GPUs would leave the more frequent failure (7 internal vs 2
  external here) wedged. Patch 0001 therefore covers every surprise removal, gated on the device being physically gone.
  **[inference, adopted by the committee; see [`review-summary.md`](review-summary.md)]**
- The patch cannot bring the internal GPU back. In the dropped state, re-plugging the charger did not re-enumerate it.
  **[measured: private notebook, 2026-11-22]** The goal there is a working session on the remaining GPUs until a reboot.

## 6. Flags checked (none helps)

| Flag | What it does in code | Helps? |
|---|---|---|
| `NVreg_EnablePCIeErrorRecovery` | Registers AER/DPC error handlers. | No. pciehp surprise removal does not call them, and nvkms ignores the flag. **[code]** |
| `RMGpuSurpriseRemoval` | 0 stops RM from marking the GPU lost. | No; 0 would make it worse. **[code]** |
| `RmDefaultTimeout`, `RmWatchDogTimeOut`, related | RM-side timeouts. | No. The nvkms loop uses a hard-coded `const NvU64 timeout = 5000000` (`nvkms-dma.c:101`) and never exits. **[code]** |
| `nvidia_drm.fbdev=0` | Skips `drm_atomic_helper_shutdown` + `releaseOwnership` at unload. | Not enough. `freeDevice` → `nvFreeDevEvo` still calls `nvEvoRestoreConsole`, which reaches the same modeset. **[code]** |
| `nvidia_drm.modeset=0` | No KMS at all. | Removes nvidia-drm from the path, but no Wayland output on any NVIDIA GPU. Not usable. **[code + inference]** |
| `RmForceExternalGpu` (historical PR #984 proposal) | Proposed force-external policy. | Not in stock 620.85.02 and removed from final A. Not an available parameter in these patches. **[code]** |

621.73.07: nvkms-dma.c, nv-pci.c, nvidia-modeset-linux.c and the rest of nvidia-modeset are byte-identical to
620.85.02. **[code, `diff -rq` of the two tags]**

## 7. Matching upstream reports (NVIDIA/open-gpu-kernel-modules)

All open, none merged, no NVIDIA fix or statement as of 2026-12-30. **[upstream]**

| # | Title (short) | Relation to this repo |
|---|---|---|
| [#1440](https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1440) | Surprise removal of a Thunderbolt eGPU while a display is in use hangs the system (compositor stuck in `nvkms_close`) | Same bug, reported on 615.78.08 with a different laptop and eGPU. A 2026-12-20 comment adds a 620.85.02 stack through `nvEvoMakeRoom`. |
| [#1415](https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1415) | Laptop dGPU randomly drops off the PCIe bus (pciehp Link Down / Card not present, Xid 79) | Same drop pattern as our internal GPU. A 2026-12-20 comment shows the same `nvEvoMakeRoom` stack with `2:0:4048:4040` on 620.85.02. |
| [#1569](https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1569) | NULL pointer dereference in `ReleaseOwnership` when the dGPU is hot-removed while a Wayland compositor holds DRM master | The next crash once the loop is gone. Patch 0001 must cover it. |
| [#1451](https://github.com/NVIDIA/open-gpu-kernel-modules/issues/1451) | Hot-unplug of a dGPU in a detachable base deadlocks in `nv_pci_remove_helper()` | The usage-count wait (the second blocker). |
| [#894](https://github.com/NVIDIA/open-gpu-kernel-modules/issues/894) | `RmCheckForExternalGpu` does not always identify an eGPU | Final 0002 exposes a topology-aware report beside stock policy; it does not change that policy. |
| [PR #985](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/985) | Thunderbolt eGPU better hot-unplug support (bdandy) | Fixes the loop but has blockers; reviewed, not taken as-is. |
| [PR #1690](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1690) | nvidia-drm: defer `nv_dev` free to DRM release, guard post-unplug `pDevice` (PM-yanmao) | Basis of the DRM lifetime part of 0001. |
| [PR #1688](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1688) | Stop interrupt/MMIO polling and clean up teardown after GPU loss (PM-yanmao) | RM-only log-storm fix; deferred. |
| [PR #984](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/984) | Add `RmForceExternalGpu` registry key (roger-pmta) | Historical idea; the override was dropped from final 0002. |
| [PR #981](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/981) | Thunderbolt detection plus longer GSP timeouts (roger-pmta) | Reviewed; replaced by reporting-only 0002. |

## 8. Related, out of scope

Why the eGPU link drops at PCIe Gen4 (and is stable when locked to Gen3) is a separate, ongoing investigation. It is
orthogonal to this hang: the hang happens after *any* removal, whatever its cause. **[inference]** The 12-30 drop was
at 8 GT/s (Gen3) and was a dock-level disconnect, not a link-speed failure. **[measured: the private Gen4 notebook's
drop inventory]**

## 9. Open questions

- The stock external verdict for bridge 8086:5786 is now measured negative, with no positive control. Confirm that
  final A's `stock=` notice and `External GPU policy:` reproduce that observation on a fresh binding.
- Does the 7.4 kernel set `is_thunderbolt` on 02:00.0? Expected yes: the bridge carries the Intel Thunderbolt VSEC
  (ID 0x1234, two capabilities) **[measured: root lspci]**, which is what the kernel checks **[code, Linux v7.4 per the
  committee]**. Not yet observed.
- Why KWin logged lines at 11:53 and 15:25 on 12-30 while the display was frozen. Not needed for the root cause.
