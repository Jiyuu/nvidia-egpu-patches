# G1 round 3 verification

The worktree already contained the implementation and initial regressions when
this verification started. Its initial F1 run passed. No claim is made that those
inherited fixes were authored test-first in this session. The pre-fix source
replay below establishes the red results without reverting the worktree:

```sh
F1_SOURCE_REF=HEAD bash tests/F1/run.sh  # exit 1: pre-fix driver sources
bash tests/F1/run.sh                   # exit 0: worktree driver sources
```

Both runs compile the healthy oracle from tag `620.85.02`. `F1_SOURCE_REF` selects
the comparison implementation and extracted fixtures, never the oracle. The
pre-fix ref tested here was `8b982abb`.

| Claim | Pre-fix result | Worktree result and coverage |
| --- | --- | --- |
| C1-wrap | FAIL: the exact 32-word window case publishes core PUT 24 followed by window PUT 0 before failing. Immediate, flip-lock, post-UPDATE wrap and progress-prefix loss cases also fail. | PASS: actual packets are staged through their stock reservation/wrap path before publishing UPDATE. Loss cases require no UPDATE publication; the prefix cases permit only complete setup methods before the protected boundary. Recovery cases cover window, immediate and flip-lock paths. |
| C4-extra | PASS: coverage addition, not a stock behavior defect. | PASS: ten healthy fixtures compare ring images, ordered PUTs and words visible at each PUT against stock. These include a full ring, two immediate UPDATEs around a wrap, and later-channel recovery. |
| N3 | FAIL: both live and retained devices are missed without an earlier loss notification. | PASS: match the last opened-GPU-ID slot, set loss and RM-detached state, retire callback storage, free a retained device, and leave the other device untouched. The already-notified retained-device test also passes. |
| N4 | FAIL: an UPDATE failure leaves the allocation and accelerator override outstanding. | PASS: failure goes through cleanup, restores accelerators, skips polling and frees the allocation. The successful path matches the extracted stock function. |

The table above records the round 3 implementation. J1 removed its temporary
PUT batching. The current paths retain healthy behavior as follows.

| Function(s) | Healthy behavior |
| --- | --- |
| `nvDmaKickoffEvo` | Publishes the same byte offset at the stock kickoff and suppresses duplicate PUTs. A failed submission is discarded at the last published PUT. |
| `nvEvoMakeRoom` | Retains per-method packet and jump placement, immediate wrap PUTs, and the stock head/chase-pad checks. |
| `UpdateCoreC3` | Emits the same interlock flags and UPDATE words with the stock kickoff. |
| `UpdateWindowC3` | Emits the same window flags, transition workaround and UPDATE words with the stock kickoff. |
| `UpdateWindowIMM` | Emits the same UPDATE data for the selected mask. Explicit mask selection also permits failure propagation for a missing selected channel. |
| `ProcessFlipLockUpdates` | Retains stock mask, pin and pass selection, including the second immediate UPDATE. |
| `nvEvoUpdateC3` | Runs the emitters in stock order. On failure it drops each affected channel's unpublished suffix. PUTs already issued to other channels can have published UPDATEs. |
| `EvoCoreReadGet` | Returns normal GET values unchanged. An all-ones read queries the shared loss predicate without independently latching loss. |
| `nvEvoPollForEmptyChannel` | Retains stock completion and timeout handling on transient all-ones GET. |
| `EvoCheckNotifier` | Retains stock completion and timeout handling on transient all-ones notifier or diagnostic GET. |
| `nvEvoWaitForCRC32Notifier` | Retains stock completion and timeout handling on transient all-ones reads. |
| `EvoDeviceMatchesGpuId` | Selects the notified device by its latched ID or an opened GPU ID; invalid unopened slots cannot match. |
| `MarkEvoDeviceLost` | Factors the existing loss latch and timer cancellation into a helper used only for removal notifications. |
| `nvKmsGpuLost` | Uses that helper with the same valid-device selection and timer cleanup. |
| `nvKmsGpuDetached` | Adds the missing opened-ID match and loss cleanup for late confirmation. Devices with other IDs are untouched. |
| `EvoForceIdleSatelliteChannelsWithAccel` | The successful path is unchanged. Failed UPDATE now uses the existing restore/free path. |

The shared loss predicate remains owned by T1. These changes do not implement a
second PCI predicate or treat an all-ones read as irreversible GPU loss. T1
canaries cover abort/retry and publication safety.

All twelve current healthy fixtures, including `protected-prefix-recovery`,
compare ring words and the complete ordered PUT trace against stock. On loss,
the fixtures check the trace through the last stock PUT and the discard of
unpublished methods.

Open risks: userspace fixtures do not emulate hardware prefetch, real PCI
removal, RM callback concurrency or power loss between separate MMIO writes.
Real-GPU removal/replug and flip-lock
testing remain necessary. N3 and N4 have no remaining failure in the modeled
paths, but that is not a hardware teardown test.

The scope check, T1/F1/T2 suites, mirrored KAPI header comparison and module
build gate pass. The build requires permission to write its ignored
`.codex/logs` directory in environments that mount `.codex` read-only.
No commit or push was performed.
