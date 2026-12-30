# Context for future sessions

Read this first when you pick up work on this repository: adjusting the patches, porting them to a new driver
version, testing on hardware, or packaging.

## State (2026-12-30)

- Root cause found and documented with evidence: [`findings.md`](findings.md).
- Two committee reviews done (PR #985, PR #981): [`review-summary.md`](review-summary.md).
- Design fixed before implementation: [`design.md`](design.md).
- **Implementation in progress** in `ogkm/` (task T1 running; T2-T4 pending). No patch exported to `patches/` yet.
- **No hardware test yet.** Ladder: [`test-plan.md`](test-plan.md).
- Target: NVIDIA open GPU kernel modules **620.85.02**, Linux **7.4** (CachyOS kernel build for Fedora 45).

## Where everything lives

| Path | Published? | What |
|---|---|---|
| `README.md` | yes | Short project description, patch list, credits, license. |
| `docs/findings.md` | yes | Incident, root cause, call chain with file:line, proof, upstream issues. |
| `docs/review-summary.md` | yes | Summary of both committee reviews. |
| `docs/design.md` | yes | Design intent of 0001 and 0002. The code is authoritative. |
| `docs/test-plan.md` | yes | Bounded hardware test ladder, stop criteria, rollback. |
| `docs/CONTEXT.md` | yes | This file. |
| `docs/evidence/` | yes | Sanitized log excerpts, signature table, source excerpts. `README.md` there lists the regeneration commands. |
| `docs/evidence/tools/` | yes | The extraction and sanitizing scripts, and `scan_private.sh`. |
| `patches/` | yes | Exported patches `0001-*.patch` (commit B) and `0002-*.patch` (commit A). Empty until export. |
| `packaging/` | yes | Planned: local akmod build recipe (see Packaging plan). Empty now. |
| `scripts/` | yes | Planned: boot-time marker check. Empty now. |
| `ogkm/` | **no** (gitignored) | Git checkout of NVIDIA/open-gpu-kernel-modules. Tag `620.85.02`, work branch `egpu-patches`. |
| `ogkm/.codex/` | no | `SPEC.md` (requirements), `TASKS.md` (T1-T4 with scopes and verify commands), `verify/build.sh`, `verify/scope.sh`, `state.json`, executor outputs. |
| `ogkm/tests/T1..T4/` | no (inside `ogkm/`) | Userspace tests per task; each has a `run.sh` that exits 0 on pass. See "Open items" about where they should end up. |
| `ref/` | **no** (gitignored) | Third-party material: AUR patch 160 rebased on 620.85.02, PR #1690 and #1688 diffs, AUR 170/220, raw committee reviews (`ref/reviews/`). |
| `logs/` | **no** (gitignored) | Build logs: `baseline-build.log` (unpatched build, used by the warning gate) and gate self-test logs. |
| `private/` | **no** (gitignored) | `terms.txt`: private words (machine names, brand and model strings) used by the sanitizer and the scan. |

Outside this repository (private, not needed to build): the investigation notebooks of the internal-GPU drops and of
the eGPU Gen4 link drops. The evidence here was extracted from them and from the system journal.

## How the patches are produced

1. Work happens in `ogkm/` on branch `egpu-patches`, based on tag `620.85.02`.
2. Tasks run strictly in order T1 → T2 → T3 → T4 (see `ogkm/.codex/TASKS.md`). Each task must pass its verify
   command; the chair then commits it as a WIP commit.
3. Final history: **commit B = T1 + T2 + T3** (surprise removal), **commit A = T4** (classification), A on top of B.
4. A committee code review over the finished B (and again after A) before any hardware test.
5. Export:

   ```bash
   cd ogkm
   git format-patch --zero-commit --no-signature -o ../patches/ 620.85.02..egpu-patches
   # -> patches/0001-<subject of B>.patch, patches/0002-<subject of A>.patch
   bash ../docs/evidence/tools/scan_private.sh ../patches   # must print "no hits"
   ```

   - The commits must use a neutral author identity (no personal name or email): `format-patch` writes the author into
     every patch header. Check before publishing.
   - Commit messages credit reused work (PR #985 bdandy, PR #1690/#1688 PM-yanmao, PR #984/#981 roger-pmta).

## Automatic gates

| Gate | What it checks |
|---|---|
| `ogkm/.codex/verify/build.sh` | Full `make modules` against `/usr/src/kernels/$(uname -r)` with `-j12`. Fails on a build error, on a missing `.ko` (nvidia, nvidia-modeset, nvidia-drm, nvidia-uvm), or on any **new warning identity** in a file changed since tag 620.85.02. A warning identity is path + diagnostic text with line and column stripped, compared against `logs/baseline-build.log`. So moved lines do not trip it, but a new kind of warning does. |
| `ogkm/.codex/verify/scope.sh REGEX...` | Every file changed since `BASEREF` (the previous task's commit) must match one of the task's allowed paths; `git diff --check` must be clean (whitespace). |
| Task-specific checks in each verify command | T1: both copies of `nvkms-kapi.h` identical; `gpuLost` present; no `nvReinitializeGlobalClientAfterGpuLost` anywhere; no added `pci_channel_offline(` call. T2: `drm_dev_enter` present. T3: exact `Surprise-removal patch: 1` in `nv-procfs.c`; no added or deleted line mentioning `nv_system_pm_lock`. T4: function-call conftest for `pci_is_thunderbolt_attached`, no `offsetof(struct pci_dev, is_thunderbolt)`, `External GPU` in `nv-procfs.c`. |
| `tests/T1/run.sh` | Userspace canary test of the push-buffer reservation/emit logic with a stubbed channel: insufficient room, all-ones GET, NULL core → no write past the buffer (canary intact), no `fifo_free_count` underflow, no PUT update; the normal case still emits. |
| `tests/T2/run.sh` | Static check: balanced `drm_dev_enter`/`drm_dev_exit` in each guarded function (atomic check/commit, master set/drop, postclose, fence callback, PRIME, semsurf), using a brace-aware scanner; no return between enter and exit without exit. |
| `tests/T3/run.sh` | Static checks: exact marker string; no `nv_system_pm_lock` in added or deleted lines; `-EPROBE_DEFER` path present; `get_device`/`put_device` balanced in new code. |
| `tests/T4/run.sh` | Truth table of the classification decision over (gsp, tbt, override), on a userspace copy of the decision function; the conftest compiles with and without the symbol. |

## Porting to a new driver version

NVIDIA ships code drops; each new version can move or change the code the patches touch. Never assume a clean apply
means a correct port.

1. **Fetch the new tag** in `ogkm/` and make a new branch from it.
2. **Apply with no fuzz:** `git am --3way` or `patch -p1 --fuzz=0 --dry-run` first. Fuzz can silently place a hunk in
   the wrong function (this is exactly what broke PR #981's conftest hunk on 620.85.02).
3. **Read every failure.** For each failed or offset hunk, find the same logic in the new code and re-apply by hand.
   Check the pieces the design depends on:
   - `nvEvoMakeRoom`, `EvoCheckNotifier`, `nvDmaSetStartEvoMethod` (push-buffer reservation, B1);
   - `nv_pci_remove_helper` call order (loss notification before `nvidia_modeset_remove`);
   - `nv_drm_dev_unload`, `nv_drm_remove`, master set/drop (DRM teardown);
   - `nvKmsSuspend`/`nvKmsResume`, `GetPerOpenDev`, the global RM client;
   - `RmCheckForExternalGpu` and the procfs information file.
   Also check whether NVIDIA fixed any of it upstream: then drop the matching hunks instead of porting them.
4. **Re-make the baseline:** build the new tag unpatched and save it as `logs/baseline-build.log`.
5. **Re-run all gates** (build, scope, `tests/T1..T4`).
6. **Committee re-review of the ported hunks** (at least every hunk that did not apply cleanly), with the diff against
   the previous version's patch.
7. **Re-test on hardware:** at minimum rungs 1, 6, 7 and 10a of the ladder; the full ladder if B's logic changed.
8. Update `findings.md` line numbers if the cited code moved (`docs/evidence/tools/cite_source.sh` on the new tree
   shows the ranges; adjust it).

## Packaging plan

Not built yet. Intended:
- **Local akmod build with the patches.** The system uses the `akmod-nvidia` 620.85.02 package with its kmod source
  package. Rebuild it locally with `patches/0001` (and later `0002`) added, so the module is rebuilt for each new kernel
  as usual.
- **Version lock** (`dnf versionlock`) on the NVIDIA driver packages, so a driver update cannot silently replace the
  patched module. A new driver version is taken only through the porting procedure above.
- **Boot check** (planned in `scripts/`): after boot, read `/proc/driver/nvidia/gpus/*/information` and warn loudly
  if any GPU lacks `Surprise-removal patch: 1` (unpatched module loaded), and show the `External GPU:` line per GPU
  (after 0002). This catches a silent fallback to the stock module.
- Keep the stock package available offline for rollback ([`test-plan.md`](test-plan.md#rollback)).

## Evidence and privacy rules (public repository)

- No usernames, home paths, hostnames, machine nicknames, emails, IP or MAC addresses, serial numbers, GPU UUIDs, or
  personal or company names. PCI addresses and PCI IDs are fine. Use the generic hardware names in
  [`evidence/README.md`](evidence/README.md#hardware-names-used-in-the-docs).
- New evidence is extracted with the scripts in `docs/evidence/tools/` (they sanitize). Never paste raw journal output.
- `private/terms.txt` holds the private words. It is gitignored. The tools refuse to run without it. On a new machine,
  recreate it: one case-insensitive regex per line (machine names, laptop and dock brand and model strings,
  employer name). The hostname is added automatically at run time. `scan_private.sh` also checks the user name, but
  only if it has 4 or more characters.
- Before every commit or publish: `bash docs/evidence/tools/scan_private.sh` (docs) and
  `bash docs/evidence/tools/scan_private.sh patches` must print "no hits".
- Numbers in the docs come from the evidence files or from scripts, never from mental arithmetic.

## Open items and deferred work

| Item | Status |
|---|---|
| PR #1688 (RM fast-fail after loss, stops the RM log storm) | Deferred. Candidate for a third patch after 0001 passes the ladder. |
| UVM guards | Deferred. Needed only if CUDA work on the eGPU at the moment of loss misbehaves (separate rung). Must use the permanent-failure test, never `pci_channel_offline()`. |
| PCIe Gen4 link stability of the eGPU | Separate investigation (private notebook). Orthogonal to this hang. Run only after the ladder passes, holding everything else constant. |
| Upstream submission | Open. NVIDIA ships code drops and has not merged the related GitHub PRs. Options: post the patches as a reference in #1440 / #1415, or open a PR. Decide after hardware tests pass. |
| Deferred-probe retry on replug | Open (see [`design.md` 3.3](design.md#33-nvidiako-removal-for-all-gpus-task-t3)). Verify on hardware that a deferred same-key probe is retried promptly. |
| GSP verdict for bridge 8086:5786 | Unknown until 0002's log line runs once. |
| Where `tests/` live | They are in `ogkm/tests/` (gitignored here). Decide at export: copy them to a top-level `tests/` in this repo and keep them out of the driver patches (e.g. `git format-patch ... -- . ':!tests'`), or ship them inside the patches. |
| Commit author identity in `ogkm/` | Must be neutral before export (see above). |
