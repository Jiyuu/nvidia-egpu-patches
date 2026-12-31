# Context for future sessions

Read this before porting, testing or packaging. State: **2026-12-31**. Public documentation describes the final
exported patches; historical review specifications contain superseded policies.

## Current state

- Target: NVIDIA open GPU kernel modules **620.85.02**, Linux **>= 7.0**; local build target Linux 7.4.
- `patches/0001-*.patch` is commit **B** (`ec7daf8e`), surprise removal for all confirmed-lost GPUs.
- `patches/0002-*.patch` is commit **A** (`78d63787`), **reporting only**. Report = stock OR Thunderbolt;
  RM external property and PCI policy remain stock. No `RmForceExternalGpu`, K1–K3/KQ/KS or pinned-importer override.
- B completed 19 committee rounds plus Fable passes; A completed 12 rounds and substantial narrowing.
  [`review-summary.md`](review-summary.md) records the fixes and the remaining diagnostic limitations.
- All ten userspace suites passed in the reviewed history and again with the exported patches applied to a fresh
  release checkout during documentation verification; see [`../tests/README.md`](../tests/README.md).
  Module build/warning gates are local tooling and are not shipped; they were not rerun in this documentation task.
- **No patched-driver hardware session yet.** Both dock-power incidents and the 12-31 classification query used
  stock drivers. The nine-drop historical table remains unchanged; 12-31 is separate evidence.
- The stock query reports the RTX 5090 behind Barlow Ridge TB5 bridge **8086:5786 as NOT external**, with successful
  statuses but no positive control. See [`findings.md`](findings.md) and the [query guide](../scripts/egpu-query/README.md).

## Trees and repository layout

| Location | State / use |
|---|---|
| Public repository, branch `main` | Exported patches, documentation, sanitized evidence, userspace tests and read-only RM query source. |
| `ogkm-final/`, branch `final` | Final two-commit driver history on tag `620.85.02`; source of the exported patches. |
| `ogkm/`, branch `egpu-patches` | Detailed reviewed B history through M8 and prototype cleanup. |
| `ogkm-a3/`, branch `commit-a3` | Detailed reduced A history, including KY override removal and final `stock=` notice label. |
| Branch `commit-a2-full-k123` | Archived larger A, including discarded tracked orderly removal. Historical reference only. |
| `docs/design.md` | Final behaviour, bounds, accepted residual risks and portability contracts. |
| `docs/test-plan.md` | Pending hardware ladder, stop criteria and rollback. |
| `docs/evidence/` | Sanitized excerpts; raw data stays local and private. |
| `tests/` | Ten standalone userspace suites, copied into a patched driver checkout to run. |
| `scripts/egpu-query/` | Read-only RM classification query and build/run guide. |
| `packaging/` | Packaging remains to be prepared. |
| Local `.codex/verify/`, build logs, review archives | Development aids, not part of the driver patches or public build requirements. |
| `private/` | Local notes and private sanitizer terms; never publish. |

Driver trees and review archives are local, ignored working material. Use relative paths in notes and describe raw
sources as “local raw logs”; never put private locations in public files. The exported patches, rather than an
intermediate WIP branch or review brief, define the deliverable.

## What's next

1. **Package with akmod.** Add B then A to a local `akmod-nvidia` 620.85.02 source-package build. Build matching
   nvidia, nvidia-modeset, nvidia-drm and nvidia-uvm modules, with stock packages available offline for rollback.
   Apply a `dnf versionlock` to the relevant NVIDIA driver packages so an update cannot silently replace the port.
2. **Prepare the boot check.** For every `/proc/driver/nvidia/gpus/*/information`, require
   `Surprise-removal patch: 1`, inspect `Surprise-removal handling: enabled|disabled`, and display
   `External GPU:` plus `External GPU policy:`. Warn on a missing marker/line or an unintended disabled setting.
   Read only those fields when preparing public diagnostics; the information file also contains private identifiers.
   `External GPU: Yes` with `stock-internal` policy is intentional. Do not equate the report with a policy override.
3. **Run the hardware session** in [`test-plan.md`](test-plan.md), B first, then A. Include powered text-console
   removal, active-flip suspend/hibernate with procfs PM, late close/replug and a native export if workloads use one.
   Record when native DMA-BUF code is not exercised; J4/J5 models may remain its only evidence.
4. **Performance review.** Compare stock, B and B+A on normal workloads with fixed kernel/link settings. Record CPU
   overhead, frame timing and eager native-mmap behaviour. Compare RTX 5090 power/clock limits and Dynamic Boost
   with and without A (the earlier A3 request); final A should leave policy unchanged. Capture `stock=` in the final
   notice, not the obsolete `gsp=` spelling. Keep hardware results separate from model-test conclusions.

## Packaging plan

The akmod recipe, versionlock setup and boot checker are pending; none is implied by a successful userspace test.
Keep matching stock packages and a boot option without NVIDIA modules. The [rollback procedure](test-plan.md#rollback)
must be usable before the first patched boot. Test the checker against both switch settings and a stock-module
fallback before relying on it.

## Export and validation

The final driver tree has B then A on the release tag. To regenerate patches in an authorized patch-maintenance
session, export that branch rather than the longer reviewed histories:

```bash
cd ogkm-final
git format-patch --no-signature -o ../patches/ 620.85.02..final
```

Check that exactly two patches contain driver changes only, credit reused work, and retain only the already
approved noreply author metadata. Run whitespace and privacy checks. Follow the application/test commands in
[`tests/README.md`](../tests/README.md) in an isolated checkout. Local full-module checks build against the target
kernel headers, require all four modules and compare warning identities (path + diagnostic, without line/column)
against an unpatched build of the same release/kernel. Those helpers and baseline logs are not shipped here.

## Porting to a new driver version

A clean apply is not proof of a correct port. Use an isolated checkout and preserve the reviewed final branch.

1. Obtain the new NVIDIA release tag and create a new port branch from it. Inspect upstream fixes first; drop
   matching hunks when the new release already supplies the required behaviour.
2. Try `git apply --check` on B then A, applying each only after its check passes. For conflicts, use a separate
   `git am --3way` workflow and inspect every resolution. For `patch`, use `--fuzz=0`; inspect offsets as well.
3. Compare old/new code at the loss predicate, notification order before modeset remove, method reservations and
   PUT boundaries, DRM admission/unplug/client ordering, callback generations, procfs PM waits and suspend balance,
   retired identity puts/probe retry, native DMA-BUF revoke and the stock external classifier's policy consumers.
4. Recheck the fragile contracts from N7: `osapi.c` section attributes retain the RM helpers in the linked module;
   the `i_mmap` walk still matches mm layout/publication rules; all three `< 7.1` DMA-BUF notification branches
   select the right APIs. Verify both mirrored `nv.h` and KAPI/interface header layouts and the ABI tag.
5. Preserve the accepted policy: stock eager mmap and PUT timing; bounded importer/fence/mmap-publication waits
   sharing the removal-entry deadline; internal drains finish when calls return; switch-off importer admission
   follows stock; A remains reporting-only. Do not resurrect old override or BAR-reservation code from the archives.
6. Build the new tag unpatched to obtain a fresh warning baseline. Adapt the tests' `620.85.02` stock oracle only
   after reviewing the changed source contracts; run all ten suites, whitespace/scope checks and a full module build.
7. Re-review changed/conflicted hunks and compare the port against the previous final patches. Update source
   citations and evidence tools if line ranges moved; do not rewrite historical incident evidence as new data.
8. Repeat at least healthy boot, idle/primary loss and replug (rungs 1, 6, 7, 10a). Repeat the full ladder if B's
   logic changed. Update package versionlock and the boot check only after the port passes its gates.

## Deferred work and limits

PR #1688 RM fast-fail/log-storm suppression, UVM guards and PCIe Gen4 link stability remain separate investigations.
CUDA-at-loss testing follows the display ladder. Natural internal-GPU loss cannot be safely forced by software
unbind; record it if it occurs. Same-identity deferred-probe retry still needs hardware confirmation.
Upstream submission and publishing follow the hardware results.

N4–N8 from the final Fable notes are incorporated into design/test/porting guidance. In particular the 30 s budget
is not a wall-clock removal guarantee. Old private/review specifications still contain superseded pinned-importer,
override and classification-policy sections; consult the final patches and public design instead of treating those
sections as current requirements.

## Evidence and privacy

No home paths, hostnames, user names, personal emails, GPU identifiers, serials, network addresses, machine nicknames
or terms from the local private terms list belong in public evidence. Use the generic hardware names in
[`evidence/README.md`](evidence/README.md). The sanitizer removes private fields; inspect excerpts as well as scanning
them. Keep raw logs private. The final documentation scan command is:

```bash
bash docs/evidence/tools/scan_private.sh README.md docs tests/README.md scripts
```

Ignore only bash-array syntax, verbatim NVIDIA assertion text and kerneldoc markers when reviewing scan hits.
Do not publish the private terms list. Scan exported patches separately during patch maintenance, allowing only
the existing approved noreply metadata. Counts and intervals in evidence must come from the retained data.
