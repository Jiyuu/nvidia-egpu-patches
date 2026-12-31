"""Check the reader guard idioms used by nvidia-drm."""

from pathlib import Path
import re
import sys


GUARDS = {
    "drv.c": (
        "__nv_drm_master_set", "nv_drm_master_drop", "nv_drm_postclose",
        "nv_drm_ioctl", "nv_drm_compat_ioctl",
    ),
    "modeset.c": ("nv_drm_atomic_check", "nv_drm_atomic_commit",
                  "__nv_drm_plane_fence_cb"),
    "fb.c": ("nv_drm_framebuffer_create",),
    "gem.c": ("nv_drm_gem_prime_import", "nv_drm_mmap"),
    "gem-nvkms-memory.c": ("__nv_drm_gem_nvkms_prime_vmap",
                           "__nv_drm_gem_nvkms_prime_vunmap", "nv_drm_dumb_create",
                           "__nv_drm_gem_nvkms_handle_vma_fault",
                           "__nv_drm_gem_nvkms_memory_prime_get_sg_table",
                           "__nv_drm_nvkms_gem_obj_init"),
    "fence.c": ("nv_drm_gem_prime_fence_event", "__nv_drm_get_semsurf_ctx_seqno",
                "__nv_drm_semsurf_ctx_reg_callbacks",
                "__nv_drm_semsurf_wait_fence_work_cb"),
    "helper.h": ("nv_drm_release_kapi_resource",),
}


def matching_delimiter(code, start, left, right):
    depth = 0
    for match in re.finditer(f"[{re.escape(left + right)}]", code[start:]):
        depth += 1 if match[0] == left else -1
        if depth == 0:
            return start + match.start()
    raise ValueError("unbalanced delimiters")


def matching_brace(code, start):
    return matching_delimiter(code, start, "{", "}")


def brace_depth(code, offset):
    prefix = code[:offset]
    return prefix.count("{") - prefix.count("}")


def function_body(code, name):
    definition = re.search(rf"\b{name}\s*\([^{{;]*\)\s*{{", code)
    if definition is None:
        raise ValueError("function definition missing")
    start = definition.end() - 1
    return code[start + 1:matching_brace(code, start)]


def local_jump_targets(active):
    # A break/continue is safe when the braced loop (or switch for break)
    # starts and finishes within the admitted region.
    controls = re.finditer(r"\b(?:(do)\s*({)|(for|while|switch|\w*for_each\w*)\s*\()",
                           active)
    for control in controls:
        kind = control[1] or control[3]
        if control[2]:
            start = control.start(2)
        else:
            end = matching_delimiter(active, control.end() - 1, "(", ")")
            brace = re.match(r"\s*{", active[end + 1:])
            if not brace:
                continue
            start = end + brace.end()
        try:
            end = matching_brace(active, start)
        except ValueError:
            # A body that continues beyond the exit is not a local target.
            continue
        yield kind, start, end


def conditional_path(body, offset):
    path = []
    for directive in re.finditer(r"(?m)^[ \t]*#[ \t]*(if|ifdef|ifndef|elif|else|endif)\b",
                                 body[:offset]):
        kind = directive[1]
        if kind in ("if", "ifdef", "ifndef"):
            path.append(directive.start())
        elif not path:
            raise ValueError("unmatched preprocessor directive")
        elif kind == "endif":
            path.pop()
        else:
            path[-1] = directive.start()
    return path


def active_sections(body):
    enters = list(re.finditer(r"\bnv_drm_(?:dev|completion)_enter\s*\(([^;]+?),\s*&([a-z_]+)\)", body))
    exits = list(re.finditer(r"\bnv_drm_dev_exit\s*\(([^;]+?),\s*([a-z_]+)\)\s*;", body))
    if not enters or len(enters) != len(exits):
        raise ValueError("unpaired enter/exit calls")

    for enter in enters:
        candidates = [exit_ for exit_ in exits if exit_[2] == enter[2]]
        if len(candidates) != 1 or enter.end() >= candidates[0].start():
            raise ValueError("exit does not match enter")
        exit_ = candidates[0]
        if re.sub(r"\s+", "", enter[1]) != re.sub(r"\s+", "", exit_[1]):
            raise ValueError("exit uses a different device")
        if conditional_path(body, enter.start()) != conditional_path(body, exit_.start()):
            raise ValueError("enter and exit must share a preprocessor branch")
        tail = body[enter.end():]
        prefix = body[:enter.start()]
        guard = re.match(r"\s*\)\s*{", tail)
        if guard and re.search(r"\bif\s*\(\s*!\s*$", prefix):
            failure_end = matching_brace(body, enter.end() + guard.end() - 1)
            failure = body[enter.end() + guard.end():failure_end].strip()
            if not re.fullmatch(r"(?:\w+\s*=\s*[^;{}]+;\s*)*"
                                r"(?:return(?:\s+[^;{}]+)?|goto\s+\w+)\s*;", failure):
                raise ValueError("failed admission can reach an exit")
            start = failure_end + 1
            if brace_depth(body, start) != brace_depth(body, exit_.start()):
                raise ValueError("exit must run on every admitted path")
            target = re.search(r"\bgoto\s+(\w+)\s*;$", failure)
            if target and not re.search(rf"(?m)^\s*{target[1]}\s*:", body[exit_.end():]):
                raise ValueError("failed admission must jump past exit")
        elif guard and re.search(r"\bif\s*\(\s*$", prefix):
            start = enter.end() + guard.end()
            end = matching_brace(body, start - 1)
            if exit_.end() > end or brace_depth(body, start) != brace_depth(body, exit_.start()):
                raise ValueError("exit must run inside the successful guard")
        else:
            assignment = re.search(r"\b(\w+)\s*=\s*$", prefix)
            if not assignment or not re.match(r"\s*;", tail):
                raise ValueError("unrecognized reader guard")
            start = enter.end()
            guarded_exit = re.search(rf"\bif\s*\(\s*{assignment[1]}\s*\)\s*{{\s*$",
                                     body[start:exit_.start()])
            if not guarded_exit or brace_depth(body, exit_.start()) != brace_depth(body, start) + 1:
                raise ValueError("exit must be conditional on successful admission")

        # A lone exit statement can follow a block, statement, or label.
        # An unbraced control head leaves the exit in its body instead.
        prefix = re.sub(r"(?m)^[ \t]*#[^\n]*", "", body[:exit_.start()])
        prefix = re.sub(r"(?m)(?:^\s*\w+:\s*)+\Z", "", prefix).rstrip()
        if not prefix.endswith((";", "{", "}")):
            raise ValueError("exit is not an unconditional statement")

        active = body[start:exit_.start()]
        for jump in re.finditer(r"\bgoto\s+(\w+)\s*;", active):
            if not re.search(rf"(?m)^\s*{jump[1]}\s*:", active[jump.end():]):
                raise ValueError(f"goto {jump[1]} can bypass reader exit")

        jumps = list(re.finditer(r"\b(break|continue)\s*;", active))
        if jumps:
            targets = list(local_jump_targets(active))
            for jump in jumps:
                if not any(start < jump.start() < end and
                           (jump[1] == "break" or kind != "switch")
                           for kind, start, end in targets):
                    raise ValueError(f"{jump[1]} can bypass reader exit")

        yield active


def main(driver):
    for suffix, functions in GUARDS.items():
        path = driver / f"nvidia-drm-{suffix}"
        # Keep line breaks for label matching and ignore braces in comments/literals.
        code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                      lambda match: "\n" * match[0].count("\n") + " ", path.read_text(), flags=re.S)
        for name in functions:
            try:
                for section in active_sections(function_body(code, name)):
                    print(f"{path.name} {name}")
                    print(section)
            except ValueError as error:
                sys.exit(f"{path.name} {name}: {error}")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
