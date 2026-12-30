# nvidia-egpu-patches

Patches for NVIDIA's open GPU kernel modules (open-gpu-kernel-modules) that make a **surprise-removed GPU** (e.g. a
Thunderbolt/USB4 eGPU whose dock loses power, or an internal dGPU that falls off the bus) tear down without hanging the
whole display stack, and that classify Thunderbolt-attached GPUs as external.

Status: **work in progress — not yet tested on hardware.** Target: driver 620.85.02, Linux 7.x.

## The problem
On surprise removal, `nv_pci_remove` → `nvidia_modeset_remove` → nvidia-drm unload → console restore →
`nvEvoMakeRoom` waits forever for a GPU that no longer exists (a `while (1)` loop with a 5 s timeout that only logs
"Error while waiting for GPU progress"), while holding the global nvkms lock and the PCI rescan lock. Every other
nvkms user (the compositor, the remaining GPU's outputs) blocks, and the device never re-enumerates. Upstream reports:
NVIDIA/open-gpu-kernel-modules #1440, #1415.

## Patches
| Patch | What |
|---|---|
| `0001` surprise removal (commit B) | nvkms fail-fast for a lost GPU, safe DRM teardown with #1690-style lifetimes, bounded removal tracking for all GPUs. Only active when the device is physically gone (`pci_dev_is_disconnected()`); healthy behaviour is unchanged. |
| `0002` eGPU classification (commit A) | Mark a GPU external when `pci_is_thunderbolt_attached()` is true (or the stock GSP check says so); expose the verdict in `/proc/driver/nvidia/gpus/*/information`. |

Patch `0002` must not be used without `0001`.

## Credits
Builds on ideas and code from NVIDIA/open-gpu-kernel-modules PR #985 (bdandy), PR #1690 and PR #1688 (PM-yanmao),
PR #984 (roger-pmta) and PR #981 (roger-pmta). The design was reviewed by a multi-model committee before
implementation (see `docs/`).

## License
Patches modify NVIDIA's dual MIT/GPL-2.0 sources and are offered under the same terms. Scripts and packaging in this
repository: MIT.
