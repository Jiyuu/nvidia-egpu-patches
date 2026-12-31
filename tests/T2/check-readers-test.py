"""Regression fixtures for the DRM reader checker."""

from pathlib import Path
import runpy
import subprocess
import sys


scanner = runpy.run_path(str(Path(__file__).with_name("check-readers.py")))

guard = """
    if (!nv_drm_dev_enter(dev, &idx)) {
        return -ENODEV;
    }
"""
exit_reader = "nv_drm_dev_exit(dev, idx);"
stock_drv = subprocess.check_output(
    ["git", "show", "620.85.02:kernel-open/nvidia-drm/nvidia-drm-drv.c"], text=True)
stock_ioctl = scanner["function_body"](stock_drv, "nv_drm_ioctl")
stock_work, stock_return, _ = stock_ioctl.rpartition("return retcode;")
assert stock_return and "drm_ioctl(filp, cmd, arg);" in stock_work

guarded_ioctl = stock_work.replace("    if (cmd == DRM_IOCTL_MODE_REVOKE_LEASE)",
                                   guard + "    if (cmd == DRM_IOCTL_MODE_REVOKE_LEASE)", 1)
cases = {
    "unbraced if": guard + "if (skip) " + exit_reader,
    "unbraced if with label": guard + "if (skip)\ndone: " + exit_reader,
    "unbraced else": guard + "if (skip) finish(); else " + exit_reader,
    "unbraced for": guard + "for (; skip; skip--) " + exit_reader,
    "break": "do {" + guard + "if (skip) break;" + exit_reader + "} while (0);",
    "continue": "do {" + guard + "if (skip) continue;" + exit_reader + "} while (0);",
    "wrong device": guarded_ioctl + "nv_drm_dev_exit(other_dev, idx);\n" + stock_return,
    "compiled-out exit": guarded_ioctl + "#if 0\n" + exit_reader + "\n#endif\n" + stock_return,
}
balanced = guard + "while (skip) { if (done) break; continue; }" + exit_reader

list(scanner["active_sections"](balanced))
list(scanner["active_sections"]("#ifdef FEATURE\n" + guarded_ioctl + exit_reader +
                                "\n" + stock_return + "\n#endif\n"))
accepted = []
for name, body in cases.items():
    try:
        list(scanner["active_sections"](body))
    except ValueError:
        continue
    accepted.append(name)

if accepted:
    sys.exit("C9 FAIL: checker accepted " + ", ".join(accepted))
print("C9 PASS: checker rejects exits that can leave a reader active")
