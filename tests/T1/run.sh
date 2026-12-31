#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/../.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT

kms=src/nvidia-modeset
common=src/common

"${CC:-cc}" -O2 -D_LANGUAGE_C -DNV_SMG_IN_NVKMS \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -include "$common/sdk/nvidia/inc/cpuopsys.h" \
    -I "$common/sdk/nvidia/inc" -I "$common/sdk/nvidia/inc/hw" \
    -I "$common/shared/inc" -I "$common/inc" \
    -I "$common/softfloat/nvidia" -I "$common/softfloat/source/include" \
    -I "$common/unix/common/utils/interface" -I "$common/unix/common/inc" \
    -I "$common/unix/nvidia-push/interface" \
    -I "$common/modeset" -I "$common/displayport/inc" -I "$common/inc/displayport" \
    -I "$kms/os-interface/include" -I "$kms/kapi/interface" \
    -I src/nvidia/arch/nvalloc/unix/include \
    -I "$kms/interface" -I "$kms/include" -I "$kms/kapi/include" -I "$kms/generated" \
    tests/T1/canary.c "$kms/src/nvkms-dma.c" "$kms/src/nvkms-evo3.c" \
    -o "$test_dir/canary"

"$test_dir/canary"
