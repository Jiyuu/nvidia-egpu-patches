# Review history

Reviews used three model families (AGY/Gemini, Codex and Claude Opus), with independent Claude Fable passes.
Raw reviews stay private. This summary uses the local review briefs and verdict files; the exported patches define
the final state. Review approvals and userspace models do not establish hardware correctness.

## Initial design reviews (2026-12-30)

The committee reviewed PR #985/AUR patch 160 and PR #981 in two rounds each: initial review, then cross-checking.
The unanimous decision was to write fresh patches on **620.85.02** rather than install either proposal as-is.

PR #985 supplied useful loss-handling ideas but its packaged variant had confirmed blockers:

| Finding | Consequence / adopted requirement |
|---|---|
| B1: failed reservation still writes a method | Push-buffer overrun and count underflow; propagate failure before writing. |
| B2: replug resets the global RM client | Healthy GPU objects can be destroyed; retain the global client and free per-device objects only. |
| Suspend/resume visits retained lost objects | Hardware access after loss; skip lost devices and release their final references. |
| In-flight commits, flip waits and late callbacks | KAPI/CRTC use after free; close admission, wake waiters and drain readers/callbacks. |
| #1569 master set/drop | Guard NULL private/KAPI state with fbdev on and off. |
| External-only tracking and stale keyed puts | Internal-GPU loss and replug are unsafe; track every lost generation. |

The AUR PM-lock bypass, global gating, `intr.c` property writes, Xid suppression and UVM transient-AER treatment were
excluded. PR #1690 provided the DRM lifetime model; PR #1688 RM fast-fail remains deferred.

PR #981 mixed classification with unrelated timeout/polling/BAR changes. Its `offsetof` test on an
`is_thunderbolt` bit-field cannot work, and its hunks misapplied on this release. The topology helper was retained
as an idea; its stability changes were rejected. Final A directly uses the Linux 7.x helper for reporting.
An all-ones read alone was ultimately kept as a retry, rather than proof of permanent loss. Earlier proposals for
external-policy changes and force-external controls were superseded by A's later narrowing.

## Commit B: 19 rounds, ending unanimous (2026-12-31)

The numbered review history runs through round 19, with an extra confirmation labeled 5b. Early approvals were
followed by fresh findings; “approved” at an intermediate round did not end review.

| Rounds / fix names | What changed |
|---|---|
| 1–3, T1–T3 then F1–F3 | Initial implementation; round 2 rejected that revision while retaining the design. F1 repaired NVKMS reservations/failure propagation and healthy traces; F2 covered DRM readers, callbacks and cleanup; F3 covered retired generations, native-export lifetimes and probe deferral. Tests compare healthy controls with stock. |
| 4, G1–G3 | Ring-wrap/partial-publication handling, generation identity/probe races, revoke and DRM teardown ordering. Temporary PUT staging was later removed. |
| 5/5b, H1–H3 | Join teardown before `.remove` returns, isolate callback registrations by generation, diagnose slow preparation, and address allocation/unplug lifetimes. A reserved removal stack was later removed as unnecessary. |
| 6–7, H5–H6 | Set Linux >= 7.0 floor and remove legacy fallbacks; add the load-time switch. Restore stock transient all-ones polling and gate loss workqueue allocation on the switch. Round 7 ended unanimous before Fable's fresh pass. |
| 8, J1 | Fable A1: orderly fbdev unregister before unplug. A2: balance suspend for the lost registration. A3: remove staged PUT batching and match stock PUT timing. Also remove the dead reserved stack. |
| 9, J2 | Break procfs-PM/lost-teardown lock cycles; use loss-safe cleanup and avoid flushing the shared queue on lost close. |
| 10, J3–J5 | J3: retry KAPI PM waits, avoid freezer/reader deadlock and drain per-device readers. J4: revoke native-export CPU mappings. J5: invalidate dynamic importers and handle delayed unmaps. |
| 11, L1 | Attempt to retain BAR mappings and retry replug after static-importer release. Complexity and indefinite waits prompted the M-series simplification; BAR holds/rescans were removed. |
| 12, M1 | Refuse static native-VRAM importers on removable GPUs. Replace BAR-resource retention with an admission policy; the temporary pinned-importer override did not survive later review. |
| 13, M2 | Share a 30 s importer/fence budget with periodic warnings; check fences even after the last mapping disappears. Residual late-DMA risk accepted by the user. |
| 14, M3 | Drop the pin override, pin callbacks and indefinite waits; own the reservation, sample fences after unmap and notify asynchronously. |
| 15, M4 | Separate notifier/revoke queues, close final-release admission and preserve stock NVIDIA-importer refusal. A fault-based mmap experiment was rejected by all three reviewers. |
| 16, M5 | Restore stock eager mmap, cache protections and mmap-time errors; bounded publication checks followed by a zap. Cover release immediately after PCI disconnection. |
| 17, M6 | Per-export PCI device reference through the last callback; orderly detach stops later loss latching on an old binding. Unanimous approval. |
| 18, M7 | Fable N1: gate static-importer refusal on the switch. N2: restore stock RM import/release locking calls. N3: skip GPU-dependent revoke cleanup after RM shutdown, log and still drain exports. |
| 19, M8 | Capture the allocator-specific range free while RM is live, then free owned arrays on N3's skip path without a dead GPU dereference. All three committee reviewers approved; Fable's confirmation also approved. |

Fable's first pass found **A1–A3**, all fixed by J1. Its second pass found **N1–N3**, fixed by M7 and completed by
M8's range-array leak fix. N4–N8 were documentation/testing/portability follow-ups: active-flip procfs sleep tests,
precise wait bounds, shared DRM budget, section/i_mmap/API porting notes, and documentation of the M-series policy.
These now appear in [`design.md`](design.md), [`test-plan.md`](test-plan.md) and [`CONTEXT.md`](CONTEXT.md).

The final B retains accepted residual risks: late peer DMA and an unpublished eager mmap after deadline expiry,
internal drains that depend on calls returning, and loss detected after an orderly-removal decision. The 30 s
deadline covers importer/fence/publication waits, not total `.remove` duration. Preserve stock and use logs to
guide any further change; see the [guiding principle](design.md#guiding-principle).

## Commit A: 12 rounds and narrowing

| Rounds / fix names | Decision and reason |
|---|---|
| 1–3, K1–K3 | The initial topology/override policy exposed connected devices with live references to early teardown. K1 added tracked orderly removal, K2 added NVKMS detach/suspend balance, and K3 closed admission before generation capture. These are historical fixes, absent from final A. |
| 4–5, KP/KQ | Rebuilt the larger A on B's changed policy, then limited admission closure to the intended tracked/lost cases. |
| 6–8, KR/KS/KT/KU | Restore stock policy with the switch off; repair an orderly-detach marker; keep PCI external policy at the stock GSP verdict with the switch on too; investigate the sticky loss flag caused by the broader RM property. |
| 9, KV | Keep RM external policy stock by default: the broader property also changes platform power/thermal handler loading on healthy GPUs. Only a temporary explicit override remained. |
| 10, KW | Preserve stock set-on-positive behaviour across adapter re-init; restore the stock legacy GPU-loss condition. |
| 11, reduced A / KX | Fable recommended measuring the stock verdict before carrying K1–K3/KQ. The read-only query returned NOT external for the target bridge, so that code would not run there. Drop the tracked orderly-removal extension and archive it as `commit-a2-full-k123`. Restore stock property write semantics. |
| 12, KY | Remove `RmForceExternalGpu` entirely. Even opt-in property changes reached sticky loss flags, inaccessible-GPU BAR checks and the platform request handler, with cases worse than stock. Final A is reporting only; the recorded Codex and AGY confirmation verdicts are APPROVE. |

Fable also reviewed the larger and reduced A designs. The final notice-label cleanup uses **`stock=`**, not the
`gsp=` spelling in intermediate briefs. B's final prototype cleanup is incorporated in the exported history.

Final A caches topology/removability, reports **stock OR Thunderbolt**, and adds `External GPU:` and
`External GPU policy:` in procfs. It changes neither the RM property nor `nv->is_external_gpu` beyond stock's
positive GSP check. It leaves PCI removal/shutdown as B plus stock. No override exists in the shipped patches.
The original “never A alone because it changes policy” warning no longer describes A; B then A remains the supplied
application/test order.

Round 12 accepted diagnostic limitations: the first notice can differ from a later classification attempt, procfs
report/policy reads are not an atomic pair, and some initialization paths leave `Unknown`. Tests do not model all
those concurrent observations. Patched-driver hardware testing and performance/power comparisons remain pending.

## Sources and credits

The summary was checked against local review briefs for B rounds 3–19 (including 5b), B Fable passes/confirmations,
A rounds 2–12 and its Fable briefs, plus final round-1 verdict files and the exported commit messages/diffs.
Historical proposals are described as such; the raw archives are not public dependencies.

Upstream references: [PR #985](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/985),
[PR #1690](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1690),
[PR #1688](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/1688),
[PR #984](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/984) and
[PR #981](https://github.com/NVIDIA/open-gpu-kernel-modules/pull/981). These are historical design references, not
claims about their current merge status. Credits to bdandy, PM-yanmao and roger-pmta for reused ideas and code.
