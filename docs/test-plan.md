# Hardware test plan

A bounded-case ladder for patches 0001 and 0002 on the test laptop (AMD Strix Point, USB4; internal RTX 5070 Ti
Laptop GPU at 64:00.0; RTX 5090 Laptop GPU in a USB4 eGPU dock with an Intel JHL9480 Barlow Ridge bridge at 03:00.0).
Sources: the final patch design, committee rounds and Fable follow-ups ([`review-summary.md`](review-summary.md)).

Status: **not run yet.** No hardware test has been done on the patched driver.

## Rules

- **Climb in order. Stop at the first failure** (stop criteria below). Fix, rebuild, and restart from rung 1.
- **n is fixed before each rung starts** (column "n"). Do not add runs after seeing a result.
- **One variable at a time.** Keep everything else constant: kernel, PCIe link settings of the eGPU (the Gen3 lock in
  use since November), compositor config, workloads. The PCIe Gen4 experiment is separate and runs only after this
  ladder passes.
- 0001 alone first (rungs 1-11). Add 0002 for rungs 12-14 after B's baseline is recorded. A is reporting-only;
  this staging separates observations and does not imply that final A changes removal policy.
- Steps that need root are run by the user. The coordinator prepares the commands and reads the logs.
- **Record per run:** `journalctl -k -b` (full, saved to disk outside `/tmp`), the procfs information files of both
  GPUs, the time of the pull or command, and pass/fail per criterion. Raw logs stay out of this public repo; only
  sanitized excerpts made with `docs/evidence/tools/` go in.

## Before rung 1

| Check | How |
|---|---|
| Build gates pass | Local module build/warning-baseline and scope checks (helpers are not shipped). For 0001, T1–T3, F1–F3, H5, J4 and J5 exit 0; also run T4 after adding A. See [`../tests/README.md`](../tests/README.md). |
| Debug options for the removal rungs | A test boot with `slub_debug=FZP`, or a KASAN kernel if available; lockdep if the kernel has it. |
| Rollback ready | Stock 620.85.02 package kept and installable offline; a GRUB entry or a known kernel command line to boot without the NVIDIA modules (see Rollback). |
| Log capture survives a desktop freeze | Persistent journal on (it is), plus a second terminal or SSH session to read logs if the desktop dies. |
| Marker and handling setting | Read `Surprise-removal patch: 1` and `Surprise-removal handling: enabled` for every GPU (or `disabled` for a planned switch-off control). Missing marker/field: stop. With A, also record `External GPU:` and `External GPU policy:`. |

## The ladder

| # | Rung | n | Pass criteria |
|---|---|---|---|
| 1 | **Healthy boot + soak**, dock attached, KWin primary on the eGPU. Normal desktop use plus a render load on each GPU and a compute load on each GPU. | 1 boot, 30 min soak; then 1 day of normal use; 1 more 30 min soak with `NVreg_EnableSurpriseRemoval=0` | Patch marker and expected handling status on both GPUs. Zero new "waiting for GPU progress", timeout, loss or WARN lines. Same behaviour as stock. |
| 2 | **Internal-GPU-only session**: cold boot with the dock absent. | 3 boots | Desktop works on the internal GPU. Internal GPU reaches its runtime-suspended idle state as on stock. No new log lines. |
| 3 | **Suspend/resume** (s2idle) with active flips before sleep, using the deployed procfs-managed NVIDIA suspend/resume services; repeat the same scenarios with handling disabled. | 3 with dock attached and outputs active; 3 dock absent, per switch setting | Resumes every time; outputs return; no stuck KAPI PM waiter, missed wakeup, freezer/reader hang or new log lines. Compare healthy resume with stock (N4). |
| 3a | **Hibernate/resume** using the procfs-managed path, with active flips before hibernate. Establish that stock hibernation works first. | 2 dock attached, 2 dock absent, per switch setting | Stock-equivalent resume, outputs and workload progress; no PM reader/freezer deadlock. If stock cannot hibernate, record this rung as untested, not passed. |
| 4 | **Module unload/reload** with all clients closed (display manager stopped, text console). | 3 | `modprobe -r nvidia_drm nvidia_modeset nvidia_uvm nvidia` and reload succeed; no oops, no leak warnings. |
| 5 | **Planned unplug** of a powered eGPU: move outputs off it, close its clients, then `echo 1 > /sys/bus/pci/devices/0000:03:00.0/remove`, then `echo 1 > /sys/bus/pci/rescan`. Repeat once with one DMA-BUF client still open. Repeat at a text console with `nvidia_drm.fbdev=1`, no DRM master and fbcon displayed on the eGPU monitor. | 2 + 1 + 1 | The **stock** path runs on the present device. With the client open it waits as stock and finishes when the client closes. The fbcon run produces no DRM-core remove-fb WARN. Rescan brings the GPU back. |
| 6 | **Surprise unplug, eGPU idle:** no outputs and no clients on the eGPU; pull the dock's power. | 3 | pciehp's remove returns (no hung task, no thread stuck in state R). Removal finishes within **30 s**. No "waiting for GPU progress" line. No D-state task. Internal GPU outputs keep working throughout. |
| 7 | **Surprise unplug, eGPU as compositor primary:** KWin primary on the eGPU, holding DRM master, outputs active, flips running, a cross-GPU DMA-BUF import, a Vulkan load on the eGPU. Pull the dock's power. | 3 | As rung 6, plus: no oops in `nv_drm_master_drop`, fence callbacks or destructors; `nvkms_lock` is released (other nvkms users make progress); KWin falls back to the remaining GPUs or can be restarted without a reboot. |
| 7a | **Native DMA-BUF held through loss**, if a target workload uses nvidia.ko native exports: keep an export open and CPU-mapped, with a supported dynamic importer if used, then lose dock power and close/unmap late. Record the actual exporter and backing; a DRM PRIME import alone is not proof of a native export. | 1 per native-export workload/backing in use; otherwise mark not exercised | Published CPU PTEs are zapped, later access SIGBUSes, new maps fail, late close/unmap is safe and importer/fence waits follow the shared deadline with diagnostics. Verify removable-VRAM static importer refusal without treating it as a regression. Save any deadline warning. |
| 8 | **Late fd and fence close:** a test client keeps `/dev/nvidia1` and a DRM fd of the eGPU open through the pull, and closes them (a) while removal is still running, (b) after it returned. | 2 each | Removal finishes within 30 s with the fds still open. The late close completes without oops, KASAN, refcount or lockdep reports. |
| 9 | **Unplug, then suspend before replug:** pull the dock's power with an output active on the eGPU, suspend, resume, then restore power. | 3 | Suspend and resume succeed while the lost device is still tracked (M1). No push-buffer or memory errors (B1). The internal GPU's outputs and compute stay healthy (B2). |
| 9a | **Loss while suspended:** with the eGPU and an output active, suspend, cut dock power while asleep, then resume before restoring power. | 3 | The internal GPU resumes and its output works. The lost GPU completes removal, and restoring power allows it to bind again. |
| 10 | **Replug.** (a) After all old fds are closed: restore dock power. (b) With an old fd still open: restore power, then close the fd. | 3 + 2 | (a) 03:00.0 re-enumerates, binds, and a new DRM device and render node work, with no reboot and no module reload. (b) The new probe is deferred while the old generation holds references (log line), then binds after the close. In both: internal GPU outputs checked before and after, unchanged. |
| 11 | **Repeat rungs 6, 7 and 10a** in a row, then once with `nvidia_drm.fbdev=0` for rung 7 (the other master-drop path, #1569). | 5 cycles + 1 | All criteria of those rungs on every cycle. |
| 12 | **Reporting check (with 0002):** read both procfs external lines and `eGPU classification: stock=.. thunderbolt=.. removable=.. -> reported=..`. Check attached boot, dock-absent boot and replug; include a switch-off control. | 1 each | If topology confirms Thunderbolt, 03:00.0 reports `Yes` with `stock-internal` policy (12-31 stock query: NO, no positive control). Internal GPU expected `No` / `stock-internal`; verify rather than assume. `Unknown` before classifier execution is valid; investigate if it persists in the active session. One notice per device generation, no override. Runtime suspend and stock policy unchanged with either switch setting. |
| 13 | **0001 + 0002 together:** repeat rungs 6, 7 and 10a once. | 1 each | As before. |
| 14 | **Performance/power comparison:** fixed workload, kernel, link settings and thermal starting conditions on stock, B and B+A; compare RTX 5090 power/clock limits, Dynamic Boost, frame timing and CPU overhead. | 3 matched workload runs per configuration | A adds only diagnostics; no new policy/limit changes. Record B's bookkeeping overhead and any repeatable regression for review. This is the earlier A3 performance request with the removed override excluded. |

**Not covered on demand:** the internal GPU's own surprise removal cannot be triggered safely. A powered software
unbind does not exercise the loss path. The internal path relies on the same code (the loss predicate is
classification-independent). Treat a natural internal drop under the patched driver as an observation: record the
pciehp, NVIDIA remove entry/exit and Xid 79 times separately, and keep the existing watchdog in place until one has been
seen.

**UVM:** the UVM guards are deferred. Do not run CUDA work on the eGPU during rungs 6-11. A separate, later rung can
pull the dock under a CUDA load to decide whether the UVM guards are needed.

**Coverage:** native nvidia.ko exports may not be used by these desktop workloads. If rung 7a cannot exercise one,
record that explicitly: J4/J5 userspace models may be the only evidence for native mmap/importer revocation. They
do not validate real peer DMA, mm publication, kernel scheduling or the freezer. No patched-driver hardware result
is implied by the stock query or the 12-30/12-31 stock incidents.

The 30 s removal target is a conservative **hardware stop criterion**, not a driver wall-clock guarantee. Waits on
importers, fences and mmap publication share a 30 s budget from removal entry; DRM teardown/preparation consumes
the same budget, so importers can receive no grace period. Internal drains (DMA-BUF lock, `flush_work`, ordinary DRM
readers, `nvkms_lock`) finish when in-flight calls return. The driver joins its revoke worker before PCI teardown.
An expiry warning must be preserved: late peer DMA or an unpublished eager mmap may survive the deadline. Stop to
review a slow removal even when it is within this documented implementation contract.

## Stop criteria (any one stops the ladder)

- Any oops, BUG, or WARN from an NVIDIA module or DRM core during the test, or a kernel crash or reboot.
- Any KASAN or slub_debug report, lockdep splat, or refcount warning.
- A hung-task report, or a task in state D for more than 30 s.
- Any "Error while waiting for GPU progress" line on the patched driver.
- Removal of a lost GPU not finished within 30 s.
- Any regression on the internal GPU: outputs freeze, flicker or vanish, render or compute fails, or it stops reaching
  its idle power state.
- A new log storm that was not there on stock.
- The marker line missing (stock module loaded by mistake).

On a stop: save the full kernel log of that boot, note the rung and run, roll back if the system is unusable, and fix
before restarting from rung 1.

## Rollback

1. **Normal:** reinstall the stock 620.85.02 driver package (kept locally), rebuild the module, remove the version
   lock if the patched package was locked, reboot. Confirm the marker line is gone.
2. **If the desktop does not come up:** at the boot menu, add
   `module_blacklist=nvidia,nvidia_drm,nvidia_modeset,nvidia_uvm` to the kernel command line. The system boots on the
   integrated AMD GPU; then do step 1.
3. **If the system hangs after a pull:** a reboot is the only recovery on stock as well; then step 1 or 2.

Packaging and the boot-time marker check are described in [`CONTEXT.md`](CONTEXT.md#packaging-plan).
