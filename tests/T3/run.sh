#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

fail()
{
    echo "T3: $*" >&2
    exit 1
}

base=620.85.02
procfs=kernel-open/nvidia/nv-procfs.c
pci=kernel-open/nvidia/nv-pci.c
core=kernel-open/nvidia/nv.c

# The entire emitted line, including its newline, must match the boot marker.
sed -n '/^nv_procfs_read_gpu_info(/,/^}/p' "$procfs" |
    grep -Fx '    seq_puts(s, "Surprise-removal patch: 1\n");' >/dev/null ||
    fail "GPU information is missing the exact surprise-removal marker"

diff=$(git diff --no-ext-diff "$base" -- kernel-open src)
if grep -E '^[-+].*nv_system_pm_lock' <<< "$diff"; then
    fail "the diff changes lines that reference nv_system_pm_lock"
fi

sed -n '/^nv_pci_probe_body$/,/^}/p' "$pci" |
    grep -E 'return -EPROBE_DEFER;' >/dev/null ||
    fail "the PCI probe does not return -EPROBE_DEFER directly"
sed -n '/^nv_pci_probe_body$/,/^}/p' "$pci" |
    grep -E 'rc = -EPROBE_DEFER;' >/dev/null ||
    fail "the PCI probe does not return -EPROBE_DEFER through unwind"

sed -n '/^static void nv_pci_remember_deferred_probe_locked(/,/^}/p' "$pci" |
    grep -Fx '    probe->pdev = pci_dev_get(pci_dev);' >/dev/null ||
    fail "deferred probe tracking does not pin the PCI device"
sed -n '/^static void nv_pci_reprobe_worker(/,/^}/p' "$pci" |
    grep -Fx '        pci_dev_put(probe->pdev);' >/dev/null ||
    fail "deferred probe cleanup does not drop the PCI device pin"

sed -n '/^void nv_linux_track_gpu_removal_locked(/,/^}/p' "$core" |
    grep -Fx '    get_device(nvl->dev);' >/dev/null ||
    fail "removal tracking does not pin the PCI device"
sed -n '/^static void nv_linux_free_removed_gpu(/,/^}/p' "$core" |
    grep -Fx '    put_device(nvl->dev);' >/dev/null ||
    fail "final release does not drop the same PCI device pin"

echo "T3: marker, PM lock, probe deferral and PCI pin checks passed"
