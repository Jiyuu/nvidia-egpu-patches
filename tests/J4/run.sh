#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/../.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
source_file=kernel-open/nvidia/nv-dmabuf.c

status=0
healthy_scenarios=(healthy healthy-enabled healthy-removable healthy-tracking-oom)
for variant in stock patched; do
    mkdir "$test_dir/$variant"
    flags=()
    if [[ $variant == stock ]]; then
        git show "620.85.02:$source_file" > "$test_dir/$variant/source.c"
        flags=(-DSTOCK)
    elif [[ -n ${J4_SOURCE_REF:-} ]]; then
        git show "$J4_SOURCE_REF:$source_file" > "$test_dir/$variant/source.c"
    else
        cp "$source_file" "$test_dir/$variant/source.c"
    fi
    if rg -q 'nv_dma_buf_wait_importers\(' "$test_dir/$variant/source.c"; then
        flags+=(-DBOUNDED_REVOKE)
    fi
    if rg -q 'struct workqueue_struct \*notify_wq' "$test_dir/$variant/source.c"; then
        flags+=(-DASYNC_NOTIFY)
    fi
    python3 - "$test_dir/$variant/source.c" > "$test_dir/$variant/driver.inc" <<'PY'
import sys
from pathlib import Path

source = Path(sys.argv[1]).read_text()
# Retain the actual mmap and VMA callbacks, revoke, and supporting types.
start = source.index("typedef struct nv_dma_buf_mem_handle")
end = source.index("static void\nnv_reset_phys_refcount", start)
print(source[start:end])
start = source.index("static void\nnv_dma_buf_vma_open(")
end = source.index("#if defined(NV_DMA_BUF_OPS_HAS_MAP)", start)
print(source[start:end])
PY
    "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function \
        "${flags[@]}" -I "$test_dir/$variant" tests/J4/mmap.c -o "$test_dir/$variant/mmap"
    for scenario in "${healthy_scenarios[@]}"; do
        "$test_dir/$variant/mmap" "$scenario" > "$test_dir/$variant/$scenario" || status=1
    done
done

for scenario in "${healthy_scenarios[@]}"; do
    if diff -u "$test_dir/stock/$scenario" "$test_dir/patched/$scenario"; then
        echo "PASS J4 $scenario: eager PTEs, mmap errors, cache protections and VMA refcounts match 620.85.02"
    else
        echo "FAIL J4 $scenario: mmap trace differs from 620.85.02"
        status=1
    fi
done
for scenario in established pending partial contended stuck pending-stuck closing pending-past-deadline pending-tracking-oom; do
    "$test_dir/patched/mmap" "$scenario" || status=1
done
exit "$status"
