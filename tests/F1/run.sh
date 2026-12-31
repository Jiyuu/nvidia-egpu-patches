#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/../.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT
stock=620.85.02
# Replay the regressions against pre-fix sources without changing the worktree.
# The healthy oracle always remains the release tag, including during replay.
export F1_SOURCE_REF=${F1_SOURCE_REF:-}
kms=src/nvidia-modeset
common=src/common
cc_flags=(
    -O2 -D_LANGUAGE_C -DNV_SMG_IN_NVKMS
    -ffunction-sections -fdata-sections -Wl,--gc-sections
    -include "$common/sdk/nvidia/inc/cpuopsys.h"
    -I "$common/sdk/nvidia/inc" -I "$common/sdk/nvidia/inc/hw"
    -I "$common/shared/inc" -I "$common/inc"
    -I "$common/softfloat/nvidia" -I "$common/softfloat/source/include"
    -I "$common/unix/common/utils/interface" -I "$common/unix/common/inc"
    -I "$common/unix/nvidia-push/interface"
    -I "$common/modeset" -I "$common/displayport/inc" -I "$common/inc/displayport"
    -I "$kms/os-interface/include" -I "$kms/kapi/interface"
    -I src/nvidia/arch/nvalloc/unix/include
    -I "$kms/interface" -I "$kms/include" -I "$kms/kapi/include" -I "$kms/generated"
)

for variant in stock patched; do
    mkdir "$test_dir/$variant"
    for path in include/nvkms-{dma,types,evo,evo3}.h src/nvkms-{dma,evo3}.c; do
        if [[ $variant == stock ]]; then
            git show "$stock:$kms/$path"
        elif [[ -n $F1_SOURCE_REF ]]; then
            git show "$F1_SOURCE_REF:$kms/$path"
        else
            cat "$kms/$path"
        fi > "$test_dir/$variant/${path##*/}"
    done
    # Trace the actual GPU-visible PUT writes in both implementations.
    sed -i '/nvDmaStorePioMethod(push_buffer->control, NVC57D_PUT, putOffset);/i\    TestPut(push_buffer->control, putOffset);' \
        "$test_dir/$variant/nvkms-dma.c"
    sed -i 's/nvDmaLoadPioMethod(pControl, NVC57D_GET)/TestGet(nvDmaLoadPioMethod(pControl, NVC57D_GET))/' \
        "$test_dir/$variant/nvkms-dma.c"
    cat > "$test_dir/trace.h" <<'EOF'
void TestPut(const void *, unsigned int);
unsigned int TestGet(unsigned int);
EOF
    variant_flags=(-Wl,--wrap=nvDmaKickoffEvo)
    if [[ $variant == stock ]]; then
        variant_flags=(-DSTOCK)
    fi
    "${CC:-cc}" -I "$test_dir/$variant" "${cc_flags[@]}" "${variant_flags[@]}" \
        -include "$test_dir/trace.h" tests/F1/dma.c \
        "$test_dir/$variant/"nvkms-{dma,evo3}.c -o "$test_dir/$variant/dma"
done

status=0
for fixture in poll-idle poll-idle-timeout poll-notifier poll-notifier-get; do
    for variant in stock patched; do
        "$test_dir/$variant/dma" "$fixture" > "$test_dir/$variant/poll" || status=1
    done
    if diff -u "$test_dir/stock/poll" "$test_dir/patched/poll"; then
        echo "PASS H6 $fixture matches stock"
    else
        echo "FAIL H6 $fixture differs from stock"
        status=1
    fi
done

for fixture in healthy stalled-wrap full-ring flip-lock-double-imm \
                   wrap-window-recovery wrap-imm-recovery wrap-flip-lock-recovery \
                   wrap-flip-lock-window-recovery wrap-flip-lock-imm-recovery \
                   wrap-after-update protected-prefix-recovery five-core-updates; do
    for variant in stock patched; do
        "$test_dir/$variant/dma" "$fixture" > "$test_dir/$variant/healthy" || status=1
    done
    if diff -u "$test_dir/stock/healthy" "$test_dir/patched/healthy"; then
        echo "PASS A3 $fixture stock ring words and PUT timing"
    else
        echo "FAIL A3 $fixture stock ring words or PUT timing differ"
        status=1
    fi
done

for claim in C1 C1-wrap-window C1-wrap-imm C1-wrap-flip-lock C1-wrap-after-update \
             C1-wrap-flip-lock-window C1-wrap-flip-lock-imm \
             C1-prefix-loss C1-protected-prefix-loss C3 C3-crc-transient O3 transient; do
    "$test_dir/patched/dma" "$claim" || status=1
done
python3 tests/F1/extract.py "$test_dir" || status=1
git show "$stock:$common/unix/common/utils/unix_rm_handle.c" > "$test_dir/unix_rm_handle.c"
"${CC:-cc}" -I "$test_dir/patched" "${cc_flags[@]}" -I "$test_dir" -I kernel-open/common/inc \
    tests/F1/fixtures.c "$test_dir/unix_rm_handle.c" -o "$test_dir/fixtures"
"$test_dir/fixtures" || status=1
exit "$status"
