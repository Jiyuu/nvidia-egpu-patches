"""Build userspace fixtures from the driver functions under test."""
import os
import re
import subprocess
import sys
from pathlib import Path

KMS = Path("src/nvidia-modeset/src")
INCLUDE = Path("kernel-open/common/inc")


def source(path, stock=False):
    ref = "620.85.02" if stock else os.environ.get("F1_SOURCE_REF")
    if ref:
        return subprocess.check_output(["git", "show", f"{ref}:{path}"], text=True)
    return path.read_text()


def function(path, name, stock=False):
    code = source(path, stock)
    match = re.search(r"(?m)^\w[^;{}]*?\b" + name + r"\s*\([^;{}]*\)\s*\{", code)
    start = match.start()
    end = code.index("\n}", match.end()) + 2
    return code[start:end]


def abi_members(path, name, stock):
    code = re.sub(r"/\*.*?\*/|//[^\n]*", "", source(path, stock), flags=re.S)
    if name.startswith("nvidia_"):
        struct = next(s for s in code.split("typedef struct {")[1:]
                      if re.search(r"}\s*" + name + r"\s*;", s))
        body = re.split(r"}\s*" + name, struct)[0]
    else:
        body = code.split(f"struct {name} {{", 1)[1].split("\n};", 1)[0]
    return re.sub(r"\s+", "", body)


def check_abi():
    tables = [
        ("nv-modeset-interface.h", "nvidia_modeset_callbacks_t", "gpu_lost"),
        ("nv-modeset-interface.h", "nvidia_modeset_rm_ops_t", "is_gpu_lost"),
        ("nvkms-kapi.h", "NvKmsKapiFunctionsTable", "isDeviceLost"),
    ]
    correct = True
    for header, struct, added in tables:
        old = abi_members(INCLUDE / header, struct, stock=True)
        new = abi_members(INCLUDE / header, struct, stock=False)
        if not new.startswith(old) or f"(*{added})" not in new[len(old):]:
            print(f"FAIL C5 {struct} changed the stock member order")
            correct = False
    return correct


def fixtures(directory):
    groups = {
        "cleanup": [
            ("nvkms.c", "GetPerOpenDevForCleanup"),
            ("nvkms.c", "GetPerOpenDev"),
            ("nvkms-surface.c", "nvEvoUnregisterSurface"),
            ("nvkms.c", "UnregisterSurface"),
            ("nvkms.c", "UnregisterVblankIntrCallback"),
        ],
        "submissions": [
            ("nvkms-evo.c", "nvDoIMPUpdateEvo"),
            ("nvkms-evo.c", "nvEvoFlipUpdate"),
        ],
        "modeset": [("nvkms-modeset.c", "KickoffModesetUpdateState")],
        "timers": [
            ("nvkms-vrr.c", "VrrUnstallTimer"),
            ("nvkms-evo.c", "UpdateLUTTimerNVKMS"),
            ("nvkms-event.c", "nvHandleDPIRQEventDeferredWork"),
        ],
        "detach": [
            ("nvkms.c", "EvoDeviceMatchesGpuId"),
            ("nvkms.c", "MarkEvoDeviceLost"),
            ("nvkms.c", "nvKmsGpuDetached"),
        ],
        "rm-free": [
            ("nvkms-rm.c", "nvRmFreeDeviceObject"),
            ("nvkms-rm.c", "nvRmFreeDeviceEvo"),
        ],
    }
    for name, entries in groups.items():
        contents = [function(KMS / file, symbol) for file, symbol in entries
                    if re.search(r"(?m)^\w[^;{}]*?\b" + symbol + r"\s*\([^;{}]*\)\s*\{",
                                 source(KMS / file))]
        if name == "submissions" and all(f.startswith("NvBool") for f in contents):
            contents.insert(0, "#define REPORTS_SUBMISSION_STATUS")
        if name == "modeset" and contents[0].startswith("static NvBool"):
            contents.insert(0, "#define REPORTS_MODESET_STATUS")
        if name == "detach" and contents:
            contents.insert(0, "#define HAS_GPU_DETACH_NOTIFICATION")
        if name == "timers":
            contents.insert(0, "\n".join(re.findall(
                r"(?m)^#define NVUPDATE_LUT_TIMER_NVKMS[^\n]+",
                source(KMS / "nvkms-evo.c"))))
        (directory / f"{name}.inc").write_text("\n\n".join(contents))

    evo3 = KMS / "nvkms-evo3.c"
    idle = "EvoForceIdleSatelliteChannelsWithAccel"
    code = source(evo3)
    state_end = code.index("} EvoIdleChannelAcceleratorState;")
    state_start = code.rindex("typedef struct {", 0, state_end)
    state_end = code.index("\n", state_end)
    (directory / "idle.inc").write_text("\n\n".join([
        code[state_start:state_end],
        function(evo3, idle, stock=True).replace(idle, "StockForceIdle"),
        function(evo3, idle),
    ]))

    rm = Path("kernel-open/nvidia/nv-modeset-interface.c")
    provider = function(rm, "nvidia_get_rm_ops")
    # Retain the actual handshake and assignment. The stubbed table needs only
    # its advertised version to show whether an old caller would be written.
    provider = re.sub(r"    const nvidia_modeset_rm_ops_t local_rm_ops = \{.*?\n    };",
                      r"    const nvidia_modeset_rm_ops_t local_rm_ops = { .version_string = NV_VERSION_STRING };",
                      provider, flags=re.S)
    original = function(rm, "nvidia_get_rm_ops")
    version = re.search(r"\.version_string\s*=\s*([^,]+),", original)[1]
    provider = provider.replace(".version_string = NV_VERSION_STRING", f".version_string = {version}", 1)
    (directory / "rm-handshake.inc").write_text(provider)

    kapi = function(Path("src/nvidia-modeset/kapi/src/nvkms-kapi.c"),
                    "nvKmsKapiGetFunctionsTableInternal")
    kapi = kapi.split("    funcsTable->systemInfo.", 1)[0] + """
    funcsTable->enumerateGpus = (void *)1;
    return NV_TRUE;
}
"""
    # Argument count is inferred so this also builds before the ABI fix.
    fixed = "patchAbi" in kapi
    kapi += """
static NvBool OldKapiCaller(struct NvKmsKapiFunctionsTable *table)
{
    return nvKmsKapiGetFunctionsTableInternal(table%s);
}
""" % (', ""' if fixed else "")
    (directory / "kapi-handshake.inc").write_text(kapi)

    # Check callers through their normal entry points as well as testing the
    # actual submission wrappers with an injected HAL failure.
    flip = function(KMS / "nvkms-flip.c", "nvFlipEvo")
    mode = function(KMS / "nvkms-modeset.c", "nvSetDispModeEvo")
    return (re.search(r"if\s*\([^;]*!nvEvoFlipUpdate\(", flip) and
            re.search(r"if\s*\([^;]*!ApplyProposedModeSetHwStateOneDisp\(", mode))


if __name__ == "__main__":
    layout = check_abi()
    callers = fixtures(Path(sys.argv[1]))
    print(("PASS" if layout else "FAIL") + " C5 stock table layout")
    print(("PASS" if callers else "FAIL") + " C2 flip/modeset caller propagation")
    sys.exit(0 if layout and callers else 1)
