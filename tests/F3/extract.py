# SPDX-License-Identifier: MIT
"""Compile the relevant driver paths with userspace stand-ins for kernel/RM calls."""

from pathlib import Path
import os
import re
import subprocess
import sys


STOCK = "620.85.02"
CORE = "kernel-open/nvidia/nv.c"
PCI = "kernel-open/nvidia/nv-pci.c"
DMA = "kernel-open/nvidia/nv-dmabuf.c"
RM = "src/nvidia/arch/nvalloc/unix/src/osinit.c"


def read(path, stock=False):
    ref = STOCK if stock else os.environ.get("F3_SOURCE_REF")
    if ref:
        return subprocess.check_output(["git", "show", f"{ref}:{path}"], text=True)
    return Path(path).read_text()


def function(source, name):
    match = re.search(r"^(?:static\s+)?[\w *]+(?:\s+|\*)" + name + r"\s*\([^;]*?\)\s*\{[\s\S]*?^}\n",
                      source, re.M)
    if match is None:
        raise ValueError(f"missing function {name}")
    return match[0]


def lock_test(source, name, variant):
    body = function(source, name)
    declarations = re.findall(r"^    (?:const )?NvBool[^;]*;", body, re.M)
    acquire = re.search(r"if \([^\n]*serverLockAllClients\(&g_resServ\)[^\n]*\)", body)[0]
    release = re.search(r"if \([^\n]*\)\s+serverUnlockAllClients\(&g_resServ\);", body)[0]
    return (f"static void {variant}_{name}(nv_state_t *nv)\n{{\n"
            + "\n".join(declarations) + f"\n    {acquire}\n    {{\n        {release}\n    }}\n}}\n")


def main(output):
    current_rm, stock_rm = read(RM), read(RM, stock=True)
    cases = [lock_test(source, name, variant)
             for source, variant in [(stock_rm, "stock"), (current_rm, "current")]
             for name in ("RmDisableAdapter", "RmShutdownAdapter")]
    core = read(CORE)
    stock_core = read(CORE, stock=True)
    for name in ("nvidia_dev_put", "nvidia_dev_put_uuid"):
        cases.append(function(stock_core, name).replace(name + "(", "stock_" + name + "("))
    for name in ("find_removing_gpu_locked", "nv_linux_retry_deferred_probe_locked",
                 "nv_linux_unlink_drained_gpu_locked", "nv_linux_finish_gpu_removal",
                 "nv_put_device_locked", "nv_put_gpu_by_key", "nv_dma_buf_dev_put",
                 "nv_linux_defer_gpu_probe_locked"):
        cases.append(function(core, name))
    pci = read(PCI)
    cases.extend(function(pci, name) for name in ("nv_pci_removal_key", "nv_pci_dev_is_lost"))
    stock_dma = function(read(DMA, stock=True), "nv_dma_buf_release")
    cases.append(stock_dma.replace("nv_dma_buf_release(", "stock_nv_dma_buf_release("))
    osapi = read("src/nvidia/arch/nvalloc/unix/src/osapi.c")
    for name in ("rm_dma_buf_free_os_ranges", "rm_dma_buf_free_bar1_ranges",
                 "rm_dma_buf_get_range_free"):
        cases.append(function(osapi, name))
    dma = read(DMA)
    for name in ("nv_dma_buf_rm_enter", "nv_dma_buf_revoke", "nv_dma_buf_release"):
        cases.append(function(dma, name))
    output.write_text("\n".join(cases))


if __name__ == "__main__":
    main(Path(sys.argv[1]))
