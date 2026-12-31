#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/../.."

test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT

stock=620.85.02
rm_source=src/nvidia/arch/nvalloc/unix/src/osinit.c
pci_source=kernel-open/nvidia/nv-pci.c
proc_source=kernel-open/nvidia/nv-procfs.c

fail()
{
    echo "FAIL T4 $*" >&2
    exit 1
}

grep -Fq 'nv->thunderbolt_attached = pci_is_thunderbolt_attached(pci_dev);' "$pci_source" ||
    fail "PCI probe does not cache the Thunderbolt topology"
grep -Fq 'nv->pci_removable = dev_is_removable(&pci_dev->dev);' "$pci_source" ||
    fail "PCI probe does not cache device removability"
if grep -Fq 'NVreg_EnableSurpriseRemoval' "$rm_source"; then
    fail "RM classification must not depend on the surprise-removal setting"
fi
if grep -Eq 'RmForceExternalGpu|NV_REG_STR_RM_FORCE_EXTERNAL_GPU|enable_surprise_removal' \
    "$rm_source" src/nvidia/interface/nvrm_registry.h "$pci_source" \
    kernel-open/common/inc/nv.h src/nvidia/arch/nvalloc/unix/include/nv.h; then
    fail "the external-GPU override must be removed"
fi
if grep -Eiq 'pci_is_thunderbolt_attached|is_thunderbolt' \
    kernel-open/conftest.sh kernel-open/nvidia/nvidia.Kbuild; then
    fail "the Linux 7.x topology helper must be called without a conftest"
fi

# Compare the GSP classifier body verbatim against the stock tag.
git show "$stock:$rm_source" |
    sed -n '/^RmCheckForExternalGpu$/,/^}/p' | tail -n +2 > "$test_dir/stock-gsp"
sed -n '/^RmCheckGspForExternalGpu$/,/^}/p' "$rm_source" |
    tail -n +2 > "$test_dir/gsp"
test -s "$test_dir/stock-gsp" && cmp "$test_dir/stock-gsp" "$test_dir/gsp" ||
    fail "the stock GSP classifier body changed"

# Compile the RM decision against a minimal userspace model.
sed -n '/^RmCheckForExternalGpu$/,/^}/p' "$rm_source" > "$test_dir/check.inc"
test -s "$test_dir/check.inc" || fail "the RM classification function is missing"
sed -n '/^osHandleGpuLost$/,/^}/p' "$rm_source" |
    sed -n '/^        if (/ { N; N; /nv->flags |= NV_FLAG_IN_SURPRISE_REMOVAL;/ { N; p; }; }' \
    > "$test_dir/lost-flag.inc"
test -s "$test_dir/lost-flag.inc" || fail "the legacy GPU-lost flag condition is missing"
sed -n '/^RmInitNvDevice(/,/^}/p' "$rm_source" |
    grep -F 'RmCheckForExternalGpu(pGpu, pCl);' >/dev/null ||
    fail "RM adapter initialization does not call the classifier"

sed -n '/seq_printf(s, "External GPU: %s/,/;/p' "$proc_source" > "$test_dir/report.inc"
test -s "$test_dir/report.inc" || fail "GPU information does not report the verdict"
sed -n '/seq_printf(s, "External GPU policy: %s/,/;/p' "$proc_source" > "$test_dir/policy.inc"
test -s "$test_dir/policy.inc" || fail "GPU information does not report the PCI policy"
cat "$test_dir/policy.inc" >> "$test_dir/report.inc"

for header in kernel-open/common/inc/nv.h src/nvidia/arch/nvalloc/unix/include/nv.h; do
    sed -n '/^typedef struct nv_state_t/,/^} nv_state_t;/p' "$header" > "$test_dir/${header%%/*}.layout"
done
test -s "$test_dir/kernel-open.layout" &&
    cmp "$test_dir/kernel-open.layout" "$test_dir/src.layout" ||
    fail "the Linux and RM nv_state_t declarations differ"
{
    grep '^#define NV_EXTERNAL_GPU_' kernel-open/common/inc/nv.h
    grep '^#define NV_FLAG_IN_SURPRISE_REMOVAL ' kernel-open/common/inc/nv.h
} > "$test_dir/definitions.inc"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I "$test_dir" \
    tests/T4/verdict.c -o "$test_dir/verdict"
"$test_dir/verdict"
