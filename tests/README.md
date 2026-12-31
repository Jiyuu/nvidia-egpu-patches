# Userspace regression suites

The ten suites exercise production functions compiled against userspace stubs, deterministic models, and static
source checks. They require Bash, Git, Python 3, a C compiler (`cc`, or set `CC`), standard Unix tools and `rg`
(ripgrep). Some use pthreads. They do not load modules, require a GPU or replace the hardware ladder.

## Prepare and run

Use a **Git checkout** of NVIDIA open GPU kernel modules at tag `620.85.02`, with that tag available locally for the
stock oracle. Apply both patches in order, then copy this repository's `tests/` into the driver's root. For example,
with the publish repository and a clean driver checkout as sibling directories, run from their parent:

```bash
cd driver-checkout
git checkout --detach 620.85.02
git apply --check ../nvidia-egpu-patches/patches/0001-*.patch
git apply ../nvidia-egpu-patches/patches/0001-*.patch
git apply --check ../nvidia-egpu-patches/patches/0002-*.patch
git apply ../nvidia-egpu-patches/patches/0002-*.patch
cp -R ../nvidia-egpu-patches/tests .

bash tests/T1/run.sh
bash tests/T2/run.sh
bash tests/T3/run.sh
bash tests/F1/run.sh
bash tests/F2/run.sh
bash tests/F3/run.sh
bash tests/H5/run.sh
bash tests/J4/run.sh
bash tests/J5/run.sh
bash tests/T4/run.sh
```

The general command is `bash tests/<X>/run.sh`, from the patched driver root. Each exits zero on success and uses
temporary build output. The publish repository is not a driver checkout, so running the suites here is insufficient.
Do not use a source tarball without the stock Git tag: several suites use `git show` and `git diff 620.85.02`.

Verified on 2026-12-31: both exported patches applied cleanly to a fresh 620.85.02 Git checkout; after copying
`tests/` into it, all ten commands above exited zero. The query-tool build was also checked separately. No module
build, module load or patched-driver hardware test was performed in that documentation verification.

## Coverage

| Suite | What it checks |
|---|---|
| T1 | Compiles NVKMS DMA/EVO production code with a canary buffer. Reservation failure, loss/abort/retry, NULL core and inaccessible reads must not overrun, underflow or publish invalid PUTs; healthy emission still works. |
| T2 | Brace/path-aware static scanner and scanner self-tests. Every admitted DRM reader path must balance enter/exit, with no return inside a live reader section. This is source structure checking, not a concurrency proof. |
| T3 | Exact procfs marker, unchanged `nv_system_pm_lock` lines, both probe-deferral returns, and balanced device references for deferred probes and retired generations. |
| F1 | Stock-vs-patched NVKMS command words and ordered PUT traces, including ring wraps, immediate/flip-lock updates, recovery, notifier polling and transient all-ones reads. Also exercises loss propagation, device matching and cleanup fixtures. J1 removed the earlier batching design. |
| F2 | Extracted DRM/NVKMS/KAPI functions under deterministic schedules: reader admission/drain, lost vs orderly client unregister/unplug, flip wakeups, callbacks and destructors, NULL master state, procfs PM lock/wakeup/freezer interleavings, sibling readers and suspend balance. Healthy controls use stock functions. |
| F3 | Removal-key policy and extracted driver lifetimes: late keyed puts, identity matching/probe retry, registration/suspend generations, stock-policy controls for orderly removal and switch settings, native-export release races, queue setup/unwind, shared deadlines, RM-already-shut-down cleanup and allocator-specific frees. Tests both DSN-export configurations. |
| H5 | Compile-time Linux >= 7.0 diagnostics, absence of added legacy PCI/DRM fallbacks/conftests, default load-time boolean switch, and the enabled/disabled procfs handling line. |
| J4 | Native-export eager CPU mmap vs stock (PFNs, protections and mmap-time errors); loss-time PTE zap, later SIGBUS, partial remaps, mmap-lock/publication contention and bounded expiry with an unpublished VMA. |
| J5 | Native-export attach/map/unmap policy and revocation: removable-VRAM static refusal, stock NVIDIA refusal first, switch-off/healthy controls, dynamic invalidation, delayed/static mappings, backing retention, reservation fences after unmap, notifier timeouts, dead dentry/release races and shared deadlines. Models Linux 7.0 with both MOVE_NOTIFY settings and later notification APIs. RM import/release bodies must match stock. |
| T4 | Extracted reporting wrapper and stock-classifier parity; topology caching, mirrored state layouts, verdict combinations, once-per-generation notice, procfs fields, set-on-positive re-init and recovered-MMIO policy. Verifies absence of the removed override and Thunderbolt conftest. |

Some suite-local notes preserve intermediate review experiments, notably the discarded fault-based mmap description
in J5. For current behaviour, use this guide, the production code and [`../docs/design.md`](../docs/design.md).
Old replay hashes mentioned in those notes need the local reviewed history and are not required to run the exported
patches' tests.

## Limits and module builds

These models do not execute a kernel scheduler/freezer, real PCI removal, live DMA or GPU power transitions.
Native DMA-BUF exports may not be used by the desktop workload at all; J4/J5 can be the only evidence for those
paths until a relevant hardware workload is identified. See [`../docs/test-plan.md`](../docs/test-plan.md).

The full module build and warning-baseline check are **local tooling, not shipped** with these suites. Build all
four modules against the intended kernel headers and compare diagnostics against the same unpatched release before
installation. Passing these tests alone does not establish module build compatibility or hardware safety.
