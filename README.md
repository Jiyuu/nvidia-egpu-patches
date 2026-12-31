# nvidia-egpu-patches

Patches for NVIDIA's open GPU kernel modules (open-gpu-kernel-modules) that make a **surprise-removed GPU** (e.g. a
Thunderbolt/USB4 eGPU whose dock loses power, or an internal dGPU that falls off the bus) tear down without hanging the
whole display stack. A second patch reports Thunderbolt-aware eGPU classification without changing driver policy.

Status: **patches exported and reviewed; patched driver not yet tested on hardware.** Target: driver 620.85.02,
Linux **>= 7.0**. Stock-driver incidents and classification measurements are documented in [`docs/findings.md`](docs/findings.md).

## The problem

On surprise removal, `nv_pci_remove` → `nvidia_modeset_remove` → nvidia-drm unload → console restore →
`nvEvoMakeRoom` waits forever for a GPU that no longer exists (a `while (1)` loop with a 5 s timeout that only logs
"Error while waiting for GPU progress"), while holding the global nvkms lock and the PCI rescan lock. Every other
nvkms user (the compositor, the remaining GPU's outputs) blocks, and the device never re-enumerates. Upstream reports:
NVIDIA/open-gpu-kernel-modules #1440, #1415.

## Patches

| Patch | What |
|---|---|
| `0001` surprise removal (commit B) | NVKMS fail-fast, DRM lifetime handling and retired-generation tracking for any confirmed-lost GPU. Importer, fence and mmap-publication waits share a 30 s budget; internal drains can take longer. Static native-VRAM importers on removable GPUs are refused while handling is enabled. |
| `0002` classification reporting (commit A) | Log `stock`, `thunderbolt`, `removable` and the reported verdict; add `External GPU:` and `External GPU policy:` to procfs. The reported verdict is stock OR Thunderbolt; all policy inputs remain stock. No force-external override. |

Apply `0001` then `0002` to a 620.85.02 checkout. See [`tests/README.md`](tests/README.md) for application and test
commands, [`docs/design.md`](docs/design.md) for bounds and accepted risks, and [`docs/test-plan.md`](docs/test-plan.md)
for the pending hardware ladder. `NVreg_EnableSurpriseRemoval=0` disables B's loss handling and importer refusal;
its lifetime bookkeeping remains compiled in. A's reporting is independent of that setting.

On 2026-12-31, a read-only RM query of the stock driver returned **not external** for the RTX 5090 behind the Barlow
Ridge TB5 bridge (8086:5786). No positive control was available. Build/run instructions and the query's limits are
in [`scripts/egpu-query/README.md`](scripts/egpu-query/README.md).

## Credits

Builds on ideas and code from NVIDIA/open-gpu-kernel-modules PR #985 (bdandy), PR #1690 and PR #1688 (PM-yanmao),
PR #984 (roger-pmta) and PR #981 (roger-pmta). The design was reviewed by a multi-model committee before
implementation (see `docs/`).

## License

Patches modify NVIDIA's dual MIT/GPL-2.0 sources and are offered under the same terms. Scripts and packaging in this
repository: MIT.
