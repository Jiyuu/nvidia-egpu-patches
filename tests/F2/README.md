# F2 deterministic DRM and procfs PM models

`bash tests/F2/run.sh` extracts production functions and compiles them against
userspace kernel stubs. Healthy controls extract stock functions from tag
`620.85.02`. This tests call ordering, admission, and resource lifetime; it does
not execute a kernel scheduler, freezer, or GPU.

## J3 round 9

Run just the new schedules:

```sh
bash tests/F2/run.sh ProcfsMissedWake ProcfsWorkerHealthy ProcfsLateLoss \
    ProcfsIoctlLoss ProcfsIoctlHealthy ProcfsCompatIoctlLoss \
    ProcfsCompatIoctlHealthy ProcfsSiblingReader
```

Prefix that command with `F2_SOURCE_REF=c3d3edfd` to run the same tests against
the pre-fix production functions. The stock comparison remains `620.85.02`.

| Schedule | Before | After | What it models |
| --- | --- | --- | --- |
| ProcfsMissedWake | FAIL | PASS | Writer releases and wakes the private queue; an ordinary rwsem reader sets WAITERS before KAPI retries, then clears it without another private wake. |
| ProcfsWorkerHealthy | PASS | PASS | Normal writer release lets the event callback finish, matching stock. |
| ProcfsLateLoss | FAIL | PASS | Loss becomes visible with the procfs writer held and no private wake. |
| ProcfsIoctlLoss / ProcfsCompatIoctlLoss | FAIL | PASS | Native/compat ioctl enters after suspend(0), then reaches the real KAPI AllocateMemory PM wait before the freezer; loss on wake must let it unwind before device resume or thaw. |
| ProcfsIoctlHealthy / ProcfsCompatIoctlHealthy | PASS | PASS | Healthy resume and thaw allow allocation with the PM read lock held, matching stock. |
| ProcfsSiblingReader | FAIL | PASS | A healthy sibling retains its per-device reader across procfs suspend while the lost GPU completes core unplug. |

The timeout stub expires once with contention still present, then makes the
rwsem readable or publishes loss without a private wake at the next expiration.
This exercises the retry loop as well as the predicate. The ioctl model checks
that the freezer can skip the waiter, no DRM-global SRCU reader is retained,
no allocation reaches hardware under the writer, the original task flags are
restored, and a loss return arranges a freezer check on return to userspace.
Removal then completes with the procfs writer and simulated device mutex still
held, before any resume or thaw needed by the reader.

Ordinary readers now hand off short DRM SRCU admission to a per-device count.
`Unplug` and `UnplugFbdev` require this count to drain before core unplug while
allowing completions and the shutdown task through their existing cutoff.
Their shutdown/completion and fbdev commit results still match stock.
`Unregister` retains its existing admission behavior. H5 no longer bans the
identifier `ordinary_readers`: it is unconditional Linux 7.x synchronization
here, not an old-kernel fallback.

Hardware validation remains necessary for actual suspend power behavior, freezer
timing, and loss during resume with both GPUs active. The 20 ms interval bounds
the requested retry delay, not scheduler latency. Lost surface unregister while
a survivor is suspended retains the existing software-only cleanup assumption.
