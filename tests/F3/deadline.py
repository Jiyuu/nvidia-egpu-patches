# SPDX-License-Identifier: MIT
"""Check PCI teardown order against stock and extract the lost-device path."""

from pathlib import Path
import re
import sys

from extract import CORE, DMA, PCI, RM, function, read


def ordered(body, *calls):
    locations = [body.index(call) for call in calls]
    assert locations == sorted(set(locations)), calls


def main(output):
    stock = function(read(PCI, stock=True), "nv_pci_remove_helper")
    source = read(PCI)
    probe = function(source, "nv_pci_probe_body")
    ordered(probe, "nv_kmem_cache_alloc_stack(&sp)", "nv_kmem_cache_free_stack(sp)",
            "\n    return 0;")
    assert "pci_remove_sp" not in source and "release_sp" not in read(DMA)
    remove = function(source, "nv_pci_remove_helper")
    admission = (function(source, "nv_pci_removal_is_lost")
                 if "static bool nv_pci_removal_is_lost(" in source else "")
    entry = function(source, "nv_pci_remove")
    ordered(entry, "jiffies + NV_PCI_LOST_REVOKE_TIMEOUT", "nv_pci_remove_helper(")
    finish = function(source, "nv_pci_finish_remove")
    worker = function(source, "nv_pci_revoke_worker")
    lost = function(source, "nv_pci_remove_lost")
    bindings = function(source, "nv_pci_revoke_bindings")
    publish = function(source, "nv_pci_publish_removal")
    linux_modeset = read("kernel-open/nvidia-modeset/nvidia-modeset-linux.c")
    init = function(linux_modeset, "nvkms_init")
    ordered(init, "sema_init(&nvkms_lock", "nvKmsModuleLoad()",
            "__rm_ops.set_callbacks(&nvkms_rm_callbacks)")
    ordered(function(linux_modeset, "nvkms_exit"), "nvkms_free_rm()",
            "nvKmsModuleUnload()")
    core = read(CORE)
    ordered(function(core, "nvidia_open_deferred"), "nv_pci_dev_is_lost(",
            "complete_all(", "down(&nvl->ldata_lock)", "nv_open_device_for_nvlfp(")
    ordered(function(core, "nv_open_device"), "nv_pci_dev_is_lost(",
            "rm_get_gpu_uuid(", "nv_start_device(")
    ordered(function(core, "nv_open_device_for_nvlfp"), "nv_pci_dev_is_lost(",
            "NV_ERR_GPU_IS_LOST", "rm_get_adapter_status_external(")

    teardown = ("nv_stop_device(", "rm_cleanup_dynamic_power_management(",
                "nv_shutdown_adapter(", "pci_set_drvdata(", "rm_free_private_state(",
                "nv_cxl_cleanup(")
    ordered(stock, "rm_notify_gpu_removal(", *teardown, "release_mem_region(",
            "NV_PCI_DISABLE_DEVICE(")
    ordered(finish, *teardown, "nv_pci_release_bar0(", "NV_PCI_DISABLE_DEVICE(")
    ordered(stock, "nv_linux_stop_open_q(", "nvidia_modeset_remove(",
            "LOCK_NV_LINUX_DEVICES()", "rm_notify_gpu_removal(")
    loss_check = "nv_pci_removal_is_lost(nvl)" if admission else "nv_pci_dev_is_lost(pci_dev)"
    ordered(remove, loss_check, "nv_pci_remove_lost(",
            "nv_linux_stop_open_q(", "nvidia_modeset_remove(nv->gpu_id, false)",
            "LOCK_NV_LINUX_DEVICES()", "rm_notify_gpu_removal(",
            "nv_pci_finish_remove(nvl, sp, false)")
    ordered(remove, "nv_kmem_cache_alloc_stack(&sp)", "rm_notify_gpu_removal(",
            "nv_pci_finish_remove(nvl, sp, false);\n\n    nv_kmem_cache_free_stack(sp);")
    ordered(lost, "queue_work(", "wait_for_completion_timeout(", "flush_work(&revoke->work)",
            "nv_pci_finish_remove(", "nvidia_modeset_gpu_detached(",
            "nv_pci_publish_removal(")
    ordered(publish, "nv_linux_remove_minor_locked(", "nv_linux_finish_gpu_removal(")
    assert "wait_event" not in lost
    assert "flush_workqueue(" not in bindings + worker + lost
    assert "nv_dma_buf_revoke(" not in stock and "nv_dma_buf_revoke(" not in remove
    assert "nv_cxl_cleanup(" not in lost
    if admission:
        ordered(admission, "nv_pci_dev_is_lost(", "WRITE_ONCE(nvl->dma_buf_revoked, true)")
        assert remove.count(loss_check) >= 3
    ordered(worker, "nv_linux_stop_open_q(",
            "nvidia_modeset_remove(", "LOCK_NV_LINUX_DEVICES()", "down(&nvl->ldata_lock)",
            "nv_pci_revoke_bindings(", "complete(")
    ordered(bindings, "rm_notify_gpu_removal(", "nv_dma_buf_revoke(", "pm_vt_switch_unregister(")
    assert "nv_dma_buf_prepare_pinned_removal" not in source
    assert "nv_pci_revoke_bindings(" not in remove
    assert "nv_pci_finish_remove(" not in worker and "nvidia_modeset_gpu_detached(" not in worker

    timeout = re.search(r"^#define NV_PCI_LOST_REVOKE_TIMEOUT .*", source, re.M)[0]
    context = re.search(r"^struct nv_pci_revoke\s*\{[^}]+\};", source, re.M)[0]
    interface = read("kernel-open/nvidia/nv-modeset-interface.c")
    callbacks = [function(interface, name) for name in
                 ("nvidia_modeset_set_callbacks", "nvidia_modeset_suspend",
                  "nvidia_modeset_resume", "nvidia_modeset_gpu_detached", "nvidia_modeset_remove")]
    stock_interface = read("kernel-open/nvidia/nv-modeset-interface.c", stock=True)
    for name in ("nvidia_modeset_suspend", "nvidia_modeset_resume"):
        callbacks.append(function(stock_interface, name).replace(name, "stock_" + name, 1))
    pm = []
    stock_core = read(CORE, stock=True)
    for name in ("nvidia_suspend", "nvidia_resume"):
        pm.append(function(core, name))
        stock_pm = function(stock_core, name).replace(name, "stock_" + name, 1)
        pm.append(stock_pm.replace("nvidia_modeset_", "stock_nvidia_modeset_"))
    predicate = function(source, "nv_pci_dev_is_lost")
    track = function(source, "nv_pci_track_lost_removal")
    stock_pci = read(PCI, stock=True)
    registration = []
    for name in ("nv_pci_register_driver", "nv_pci_unregister_driver"):
        registration.append(function(source, name))
        stock_body = function(stock_pci, name).replace(name, "stock_" + name, 1)
        # The stock void function returns a void expression, a GNU extension.
        registration.append(stock_body.replace("return pci_unregister_driver(",
                                               "pci_unregister_driver("))
    dma = read(DMA)
    export = [function(core, "nv_dma_buf_dev_get")] + [
        function(dma, name) for name in
        ("nv_dma_buf_rm_enter", "nv_dma_buf_release", "nv_dma_buf_vma_open",
         "nv_dma_buf_vma_release")
    ]
    # Run the stock usage-wait policy and the classification wrapper against
    # the same teardown model, without importing tracked orderly removal.
    stock_remove = stock[:stock.index("    nvl->coherent_link_info")].replace(
        "nv_pci_remove_helper(", "stock_nv_pci_remove_helper(", 1)
    stock_remove = re.sub(r"    NvU8 regs_bar_index = [^;]+;\n", "", stock_remove)
    stock_remove = stock_remove.replace("nvidia_modeset_remove(nv->gpu_id);",
                                        "nvidia_modeset_remove(nv->gpu_id, false);")
    stock_remove += ("    nv_pci_finish_remove(nvl, sp, false);\n"
                     "    nv_kmem_cache_free_stack(sp);\n"
                     "    return;\n\n"
                     "done:\n"
                     "    UNLOCK_NV_LINUX_DEVICES();\n"
                     "    nv_kmem_cache_free_stack(sp);\n}\n")
    stock_rm = read(RM, stock=True)
    stock_policy = re.search(r"^    // Configure eGPU setting\n(.*?)^    status->rmStatus",
                             stock_rm, re.M | re.S)[1]
    classification = [
        "static void stock_classify(OBJGPU *pGpu, OBJCL *pCl)\n{\n"
        "    nv_state_t *nv = NV_GET_NV_STATE(pGpu);\n"
        + stock_policy.replace("RmCheckForExternalGpu(", "RmCheckGspForExternalGpu(")
        + "}\n",
        function(read(RM), "RmCheckForExternalGpu"),
    ]
    definitions = re.findall(r"^#define NV_EXTERNAL_GPU_.*",
                             read("kernel-open/common/inc/nv.h"), re.M)
    output.write_text("\n".join((*definitions, *classification,
                                  timeout, context, *callbacks, *pm, predicate, admission, track,
                                  bindings, worker,
                                  publish,
                                  lost, remove, stock_remove, entry, *registration, *export)))
    print("PASS m1 RM notification precedes revoke")
    print("PASS G2-2 adapter shutdown, RM free and CXL cleanup follow stock order")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(Path(sys.argv[1])))
