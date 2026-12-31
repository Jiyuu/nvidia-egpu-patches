#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
source_file=kernel-open/nvidia/nv-dmabuf.c
pci_file=kernel-open/nvidia/nv-pci.c
headers=(kernel-open/common/inc/nv-linux.h kernel-open/common/inc/nv-proto.h)
read_source()
{
    if [[ -n ${J5_SOURCE_REF:-} ]]; then
        git show "$J5_SOURCE_REF:$1"
    else
        cat "$1"
    fi
}
# CONFIG_DMABUF_MOVE_NOTIFY controls implicit pins on Linux 7.0 only.
configs=(458752:0 458752:1 459776:1)
for variant in stock patched; do
    mkdir "$tmp/$variant"
    flags=()
    if [[ $variant == stock ]]; then
        git show "620.85.02:$source_file" > "$tmp/source.c"
        flags=(-DSTOCK)
    else
        read_source "$source_file" > "$tmp/source.c"
        if rg -q 'exp_info\.resv *= *&priv->resv' "$tmp/source.c"; then
            flags+=(-DOWN_RESV)
        fi
        if rg -q 'struct workqueue_struct \*notify_wq' "$tmp/source.c"; then
            flags+=(-DASYNC_NOTIFY)
        fi
        if rg -q 'nv_dma_buf_wait_importers\(' "$tmp/source.c"; then
            flags+=(-DBOUNDED_REVOKE)
        fi
    fi
    python3 - "$tmp/source.c" > "$tmp/$variant/driver.inc" <<'PY'
import sys
from pathlib import Path

source = Path(sys.argv[1]).read_text()
start = source.index("typedef struct nv_dma_buf_mem_handle")
end = source.index("static void\nnv_reset_phys_refcount", start)
param = source.find("static bool NVreg_AllowPinnedRemovableExport")
if param != -1:
    print(source[param:start])
print(source[start:end])
PY
    python3 - "$tmp/source.c" > "$tmp/$variant/callbacks.inc" <<'PY'
import sys
from pathlib import Path

source = Path(sys.argv[1]).read_text()
start = source.index("static int\nnv_dma_buf_attach(")
policy = source.rfind("static bool nv_dma_buf_attachment_revocable(", 0, start)
if policy != -1:
    start = policy
end = source.index("static void\nnv_dma_buf_release(", start)
if "nv_dma_buf_rm_enter" in source:
    end = source.index("static void\nnv_dma_buf_vma_open(", end)
print(source[start:end])
start = source.index("static const struct dma_buf_ops nv_dma_buf_ops =")
end = source.index("};", start) + 2
ops = source[start:end]
print("\n".join(line for line in ops[:ops.index("#if")].splitlines()
                if (".release" not in line or "nv_dma_buf_rm_enter" in source) and ".mmap" not in line))
print("};")
PY
    for config in "${configs[@]}"; do
        IFS=: read -r version move_notify <<< "$config"
        binary="$tmp/$variant/importer-$version-$move_notify"
        "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter \
            -Wno-missing-field-initializers -DLINUX_VERSION_CODE="$version" \
            -DMOVE_NOTIFY="$move_notify" -pthread "${flags[@]}" -I "$tmp/$variant" \
            tests/J5/importer.c -o "$binary"
        for scenario in healthy-removable-sysmem healthy-vram healthy-coherent healthy-removable-external \
                        healthy-removable-foreign healthy-removable-dynamic-vram \
                        healthy-removable-dynamic-coherent healthy-nvidia-vram healthy-removable-nvidia-vram \
                        healthy-nvidia-sysmem \
                        healthy-dynamic-nvidia-vram healthy-removable-dynamic-nvidia-vram \
                        healthy-removable-nvidia-sysmem \
                        healthy-disabled-removable-vram healthy-disabled-removable-nonpci-vram \
                        healthy-disabled-tegra-nonpci-vram healthy-disabled-removable-nvidia-vram \
                        exporter-ops; do
            "$binary" "$scenario" >> "$tmp/$variant/healthy"
        done
    done
done

status=0
if read_source "$source_file" | python3 -c '
import subprocess
import sys

source = sys.stdin.read()
stock = subprocess.check_output(
    ["git", "show", "620.85.02:kernel-open/nvidia/nv-dmabuf.c"], text=True)

def body(text, name):
    start = text.index(name + "\n(")
    return text[start:text.index("\n}\n", start) + 3]

sys.exit(any(body(source, name) != body(stock, name) for name in
             ("nv_dma_import_dma_buf", "nv_dma_release_dma_buf")))
'; then
    echo "PASS J5 N2 RM DMA-BUF import/release calls and bodies match 620.85.02"
else
    echo "FAIL J5 N2 RM DMA-BUF import/release calls or bodies differ from 620.85.02"
    status=1
fi
if diff -u "$tmp/stock/healthy" "$tmp/patched/healthy"; then
    echo "PASS J5 attach and core map traces match 620.85.02"
else
    echo "FAIL J5 attach and core map traces differ from 620.85.02"
    status=1
fi
for config in "${configs[@]}"; do
    IFS=: read -r version move_notify <<< "$config"
    echo "J5 LINUX_VERSION_CODE=$version CONFIG_DMABUF_MOVE_NOTIFY=$move_notify"
    for scenario in disabled-vram refuse-vram refuse-coherent refuse-vram-no-notify \
                    dynamic-removable-vram fenced-dynamic-vram delayed-vram static-vram static-sysmem delayed-sysmem \
                    static-external static-coherent static-foreign bounded-static-vram \
                    bounded-delayed-removable-vram bounded-fenced-preunmap-dynamic-vram \
                    signaled-fenced-preunmap-dynamic-vram bounded-fenced-delayed-vram \
                    bounded-multi-export-delayed-removable-vram dead-dentry-fenced-preunmap-dynamic-vram \
                    released-fenced-preunmap-dynamic-vram released-bounded-fenced-preunmap-dynamic-vram \
                    publish-on-unmap-dynamic-vram \
                    blocked-notify-dynamic-vram blocked-notify-dynamic-sysmem; do
        "$tmp/patched/importer-$version-$move_notify" "$scenario" || status=1
    done
done
if read_source "$source_file" | python3 -c '
import re
import sys

source = sys.stdin.read()
sys.exit(not (re.search(r"wait_event_timeout\([^;]*list_empty_careful\(&wait_priv->dma_mappings\)", source)
             and "list_del_init_careful(&mapping->entry)" in source))
'; then
    echo "PASS J5 lockless unmap wait uses paired careful list operations"
else
    echo "FAIL J5 lockless unmap wait uses paired careful list operations"
    status=1
fi
if read_source "$source_file" | rg -q 'module_param\(NVreg_AllowPinnedRemovableExport,|NV_DMA_BUF_WAIT_PIN'; then
    echo "FAIL J5 pin override and indefinite wait are present"
    status=1
else
    echo "PASS J5 pin override and indefinite wait are absent"
fi
for path in "$source_file" "$pci_file" "${headers[@]}"; do
    read_source "$path" >> "$tmp/bar-symbols.c"
done
if grep -Eq '\b(bar_held|[[:alnum:]_]*dma_buf_bar[[:alnum:]_]*|nv_pci_rescan_dma_buf_slot|pci_scan_slot|pci_bus_add_devices|pci_lock_rescan_remove)\b' "$tmp/bar-symbols.c"; then
    echo "FAIL J5 DMA-BUF BAR reservation and slot rescan symbols remain"
    status=1
else
    echo "PASS J5 DMA-BUF BAR reservation and slot rescan symbols removed"
fi
exit "$status"
