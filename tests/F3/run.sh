#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/../.."
test_dir=$(mktemp -d)
trap 'rm -rf "$test_dir"' EXIT

# Use the stock UUID width when checking the new policy's key layout.
stock_uuid_len=$(git show 620.85.02:kernel-open/common/inc/nv.h |
    sed -nE 's/^#define GPU_UUID_LEN[[:space:]]+\(([0-9]+)\)$/\1/p')
if [[ ! $stock_uuid_len =~ ^[0-9]+$ ]]; then
    echo "F3: could not read the GPU UUID length from tag 620.85.02" >&2
    exit 1
fi

status=0
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic \
    -DSTOCK_GPU_UUID_LEN="$stock_uuid_len" -I kernel-open/common/inc \
    tests/F3/removal-policy.c -o "$test_dir/removal-policy"
"$test_dir/removal-policy" || status=1

python3 tests/F3/extract.py "$test_dir/driver.inc"
for dsn_exported in 1 0; do
    echo "F3: pci_get_dsn exported = $dsn_exported"
    if "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic \
        -DSTOCK_GPU_UUID_LEN="$stock_uuid_len" \
        -DNV_IS_EXPORT_SYMBOL_PRESENT_pci_get_dsn="$dsn_exported" \
        -I kernel-open/common/inc -I "$test_dir" tests/F3/driver.c -o "$test_dir/driver"; then
        "$test_dir/driver" || status=1
    else
        status=1
    fi
done
if python3 -B tests/F3/deadline.py "$test_dir/deadline.inc"; then
    "${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I "$test_dir" \
        tests/F3/deadline.c -o "$test_dir/deadline"
    "$test_dir/deadline" || status=1
else
    status=1
fi
exit "$status"
