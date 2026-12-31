# Read the stock RM external-GPU verdict

`egpu_query.c` asks the loaded NVIDIA Resource Manager (RM) for
`NV2080_CTRL_GPU_INFO_INDEX_SURPRISE_REMOVAL_POSSIBLE` through `NV2080_CTRL_CMD_GPU_GET_INFO_V2`. This reads
`PDB_PROP_GPU_IS_EXTERNAL_GPU`, which stock 620.85.02 sets from its GSP bridge check. It queries **policy**, not
Linux Thunderbolt topology and not a guarantee that removal is safe.

The query allocates temporary RM client/device/subdevice handles, issues GET controls and frees the handles. It
opens NVIDIA device nodes with `O_RDWR` because the ioctl API requires it; it does not set policy, remove a device
or write a registry override. Handle allocation can initialize/wake an adapter, so record the context of the query.

## Build and run

From the publish repository root, set `driver_src` to a 620.85.02 source checkout (stock sources work). No kernel
module build is needed:

```bash
driver_src=../driver-checkout
cc -O2 -Wall -Wextra \
  -I"$driver_src/src/common/sdk/nvidia/inc" \
  -I"$driver_src/src/nvidia/arch/nvalloc/unix/include" \
  -I"$driver_src/kernel-open/common/inc" \
  scripts/egpu-query/egpu_query.c -o /tmp/egpu-query
/tmp/egpu-query
```

The loaded driver must provide accessible `/dev/nvidiactl` and `/dev/nvidia*` nodes. If device permissions require
it, run `sudo /tmp/egpu-query`. The documented build succeeds with one signed/unsigned loop-comparison warning
under `-Wall -Wextra`; no source changes are needed for this documentation workflow.

Each line identifies a PCI BDF and prints `dev_alloc`, `subdev_alloc`, `get_info` and
`SURPRISE_REMOVAL_POSSIBLE(rm_external)=YES|NO|?`. Interpret YES/NO only when all displayed statuses are zero;
`?` or any failing allocation/query status is not a negative verdict. Initial metadata queries have limited error
reporting, so cross-check the BDF against the intended device. A zero process exit status alone is not validation
of every query.

## Measurement (2026-12-31)

On **stock 620.85.02**, both the internal RTX 5070 Ti and the RTX 5090 behind the Barlow Ridge TB5 bridge
**8086:5786** returned **NO**, with all displayed statuses zero. The sanitized output is in
[`../../docs/evidence/egpu-classification-2026-12-31.txt`](../../docs/evidence/egpu-classification-2026-12-31.txt).
Source: local raw logs. **No positive control was available**, so this establishes the observed negative replies,
not validation against a known stock-approved external GPU.

Final commit A leaves this policy result unchanged. It can separately report `External GPU: Yes` from Thunderbolt
ancestry while procfs says `External GPU policy: stock-internal`. Its notice uses
`eGPU classification: stock=... thunderbolt=... removable=... -> reported=...`.
