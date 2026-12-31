"""Compile the driver functions under test with userspace kernel stubs."""

import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile


DRM = Path("kernel-open/nvidia-drm")
STOCK = "620.85.02"


def functions(code, predicate):
    """Extract functions without pulling their kernel include dependencies."""
    code = re.sub(r"/\*.*?\*/|//[^\n]*", "", code, flags=re.S)
    for match in re.finditer(r"(?m)^(\w[^;{}]*?\b(\w+)\s*\([^;{}]*\)\s*)\{", code):
        if not predicate(match[2]):
            continue
        depth = 1
        for brace in re.finditer(r"[{}]", code[match.end():]):
            depth += 1 if brace[0] == "{" else -1
            if depth == 0:
                yield code[match.start():match.end() + brace.end()]
                break


def read(path, stock):
    if stock:
        return subprocess.check_output(["git", "show", f"{STOCK}:{path}"], text=True)
    if ref := os.environ.get("F2_SOURCE_REF"):
        return subprocess.check_output(["git", "show", f"{ref}:{path}"], text=True)
    return path.read_text()


def select(path, names, stock=False):
    return "\n\n".join(functions(read(path, stock), names.__contains__))


def stock_functions(path, names):
    code = select(path, names, stock=True)
    for name in names:
        code = re.sub(rf"\b{name}\b", "stock" + name, code)
    return code


def stock_teardown_order():
    unload = select(DRM / "nvidia-drm-drv.c", {"nv_drm_dev_unload"}, stock=True)
    hooks = ["drm_atomic_helper_shutdown", "releaseOwnership"]
    offsets = [unload.index(hook + "(") for hook in hooks]
    assert offsets == sorted(offsets)
    plane = select(DRM / "nvidia-drm-modeset.c", {"__nv_drm_plane_fence_cb"}, stock=True)
    semsurf = select(DRM / "nvidia-drm-fence.c", {"__nv_drm_semsurf_wait_fence_work_cb"}, stock=True)
    assert "signalDisplaySemaphore(" in plane and "registerSemaphoreSurfaceCallback(" in semsurf


def generate(directory):
    helper = read(DRM / "nvidia-drm-helper.h", stock=False)
    # Include the reader helpers in declaration order.
    reader = functions(helper, lambda name: name.startswith(("nv_drm_dev_enter",
                                                             "nv_drm_dev_exit",
                                                             "nv_drm_completion_enter")))
    gem = DRM / "nvidia-drm-gem-nvkms-memory.c"
    gem_functions = {
        "__nv_drm_gem_nvkms_handle_vma_fault",
        "__nv_drm_gem_nvkms_memory_prime_get_sg_table",
        "__nv_drm_nvkms_gem_obj_init",
    }
    driver = DRM / "nvidia-drm-drv.c"
    removal = {"nv_drm_remove", "nv_drm_remove_devices", "nv_drm_dev_destroy",
               "nv_drm_dev_unload"}
    fence = DRM / "nvidia-drm-fence.c"
    semsurf_release = {"__nv_drm_semsurf_cancel_waits", "__nv_drm_semsurf_release_kapi"}
    sections = [
        "\n\n".join(reader),
        select(DRM / "nvidia-drm-modeset.c", {"__nv_drm_plane_fence_cb"}),
        select(fence, {"__nv_drm_semsurf_wait_fence_work_cb"}),
        stock_functions(fence, {"__nv_drm_semsurf_fence_ctx_destroy"}),
        select(fence, semsurf_release),
        select(driver, removal | {"nv_drm_stop_readers", "nv_drm_stop_ordinary_readers",
                                   "nv_drm_publish_loss", "nv_drm_ioctl",
                                   "nv_drm_compat_ioctl"}),
        stock_functions(driver, removal),
        select(gem, gem_functions),
        stock_functions(gem, gem_functions),
    ]
    assert all(sections)
    (directory / "driver-functions.h").write_text("\n\n".join(sections))

    linux_modeset = Path("kernel-open/nvidia-modeset/nvidia-modeset-linux.c")
    kapi = Path("src/nvidia-modeset/kapi/src")
    pm_functions = [
        (linux_modeset, {"nvkms_suspend", "nvkms_resume",
                         "nvkms_close_pm_locked", "nvkms_close_pm_unlocked",
                         "nvkms_close_from_kapi", "nvkms_ioctl_from_kapi",
                         "nvkms_lock_pm_from_kapi", "nvkms_unlock_pm_from_kapi"}),
        (kapi / "nvkms-kapi-notifiers.c", {"nvKmsKapiFreeNisoSurface"}),
        (kapi / "nvkms-kapi.c", {"DeclareEventInterest", "KmsFreeDevice",
                                "DestroySurface", "UnregisterVblankIntrCallback",
                                "AllocateMemory"}),
    ]
    helpers = {"nvkms_kapi_pm_read_lock", "nvkms_kapi_event_kthread_q_callback",
               "nvkms_close_data", "nvkms_free_closed_kapi_open",
               "nvkms_ioctl_from_kapi_common", "nvkms_ioctl_from_kapi_cleanup"}
    current_pm = [select(path, names | helpers if path == linux_modeset else names)
                  for path, names in pm_functions]
    stock_pm = "\n\n".join(select(path, names, stock=True) for path, names in pm_functions)
    for _, names in pm_functions:
        for name in names:
            stock_pm = re.sub(rf"\b{name}\b", "stock" + name, stock_pm)
    assert all(current_pm) and stock_pm
    (directory / "procfs-functions.h").write_text("\n\n".join([*current_pm, stock_pm]))


def main():
    stock_teardown_order()
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        generate(directory)
        cases = ["C7", "A3", "C8", "Unplug", "UnplugFbdev", "Unregister", "WaitRetirement",
                 "FbdevLoss"]
        lifetime_cases = ["Loss", "LossOpen", "ProcfsHealthy", "ProcfsLoss",
                          "ProcfsMissedWake", "ProcfsWorkerHealthy", "ProcfsLateLoss",
                          "ProcfsIoctlLoss", "ProcfsIoctlHealthy", "ProcfsSiblingReader",
                          "ProcfsCompatIoctlLoss", "ProcfsCompatIoctlHealthy"]
        selected = sys.argv[1:] or cases + lifetime_cases
        binary = directory / "canary"
        subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra",
                        "-Wno-unused-parameter", "-Wno-unused-function",
                        "-Werror=implicit-function-declaration", "-DNV_LINUX",
                        "-I", str(directory), "tests/F2/canary.c", "-o", str(binary)],
                       check=True)
        print("F2: Linux 7.x DRM reader and unplug semantics", flush=True)
        results = [subprocess.run([binary, case]).returncode for case in selected]
        return int(any(results))


if __name__ == "__main__":
    sys.exit(main())
