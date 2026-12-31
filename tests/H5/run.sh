#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/../.."

status=0
fail()
{
    echo "FAIL H5 $*" >&2
    status=1
}

# Limit the check to patch additions so NVIDIA's stock compatibility stays intact.
# ordinary_readers now drains Linux 7.x per-device users before unplug (J3),
# rather than serving as an old-kernel substitute for DRM SRCU.
added=$(git diff --no-ext-diff --unified=0 620.85.02 -- kernel-open |
    sed -n '/^+++ /d; s/^+//p')
pci_apis='pci_dev_is_disconnected|pci_get_dsn'
drm_apis='drm_dev_enter|drmm_add_action_or_reset|drmm_mode_config_init'
if grep -E \
    -e 'NV_PCI_(DEV_IS_DISCONNECTED|GET_DSN)_PRESENT|pci_channel_io_perm_failure|pdev->error_state' \
    -e 'NV_DRM_(DEV_ENTER|DEV_FINI|DRMM_ADD_ACTION_OR_RESET|DRMM_MODE_CONFIG_INIT)_PRESENT' \
    -e 'mode_config_initialized|drm_dev_fini|nv_drm_unplug_keeps_ref' \
    -e "conftest_($pci_apis|$drm_apis)" \
    -e "^[[:space:]]*($pci_apis|$drm_apis)\)" \
    -e "NV_CONFTEST_.* \+= ($pci_apis|$drm_apis)$" \
    -e 'defined\(DRM_IOCTL_MODE_(GETFB2|CLOSEFB)\)' <<< "$added"; then
    fail "patch additions contain old-kernel fallbacks or their conftests"
fi

message='nvidia-egpu-patches require Linux >= 7.0'
for source in kernel-open/nvidia/nv-pci.c \
              kernel-open/nvidia-modeset/nvidia-modeset-linux.c \
              kernel-open/nvidia-drm/nvidia-drm-drv.c; do
    if ! guard=$(grep -F -B 1 -A 1 "#error \"$message\"" "$source"); then
        fail "missing kernel floor in ${source##*/}"
        continue
    fi
    if diagnostic=$({ echo '#define KERNEL_VERSION(a, b, c) ((a) * 65536 + (b) * 256 + (c))'
                      echo '#define LINUX_VERSION_CODE KERNEL_VERSION(6, 19, 255)'
                      echo "$guard"
                    } | "${CC:-cc}" -E -x c - 2>&1 >/dev/null) || [[ $diagnostic != *"$message"* ]]; then
        fail "${source##*/} must reject a kernel below 7.0 with the expected diagnostic"
    fi
    if ! { echo '#define KERNEL_VERSION(a, b, c) ((a) * 65536 + (b) * 256 + (c))'
           echo '#define LINUX_VERSION_CODE KERNEL_VERSION(7, 0, 0)'
           echo "$guard"
         } | "${CC:-cc}" -E -x c - >/dev/null; then
        fail "${source##*/} must accept Linux 7.0"
    fi
done

grep -Fxq 'bool NVreg_EnableSurpriseRemoval __ro_after_init = true;' kernel-open/nvidia/nv-pci.c &&
    grep -Fxq 'module_param(NVreg_EnableSurpriseRemoval, bool, 0444);' kernel-open/nvidia/nv-pci.c ||
    fail "expected a load-time boolean parameter enabled by default"
gpu_info=$(sed -n '/^nv_procfs_read_gpu_info(/,/^}/p' kernel-open/nvidia/nv-procfs.c)
if ! grep -Fq '"Surprise-removal handling: %s\n"' <<< "$gpu_info" ||
   ! grep -Fq 'NVreg_EnableSurpriseRemoval ? "enabled" : "disabled"' <<< "$gpu_info"; then
    fail "GPU information must report the parameter's enabled or disabled status"
fi

if (( status == 0 )); then
    echo "PASS H5 Linux 7.0 floor, fallback removal and load-time switch declarations"
fi
exit "$status"
