# Evidence

Sanitized raw excerpts that back the claims in [`../findings.md`](../findings.md). Every file here was produced by a
script in [`tools/`](tools/). Nothing in these files was typed in by hand: counts, intervals and durations are computed
by the scripts.

## Files

| File | What it shows | Made by |
|---|---|---|
| `incident-2026-12-30-kernel.log` | Kernel journal of the eGPU incident, 09:45:55 to 09:52:30, deduplicated. Includes the hung-task report at 09:52:16 with the stuck pciehp thread's stack. | `extract_incident.py` |
| `incident-2026-12-30-timeline.txt` | First time of each key event (dock drop, Xid 79, nvidia-drm removal, dock re-authorization, first loop line, hung task) and its offset from the pciehp "Link Down", to microseconds. | `incident_timeline.py` |
| `incident-2026-12-30-compositor.txt` | Every KWin log line from the incident to the end of that boot. | `extract_compositor.py` |
| `drop-signatures.tsv` | One row per GPU drop found in the retained journal (7 internal-GPU drops, 2 eGPU drops): versions, Xid 79, loop counts and intervals, hung-task holder and its state, re-enumeration. | `drop_signature.py` |
| `drop-signatures-summary.txt` | How many drops share each part of the signature. | `summarize_signatures.py` |
| `internal-drop-2026-11-22.txt` | Lines from the private investigation notebook of the internal-GPU drops: live state, task stacks taken while wedged, ring buffer. | `extract_internal_drop_notes.py` |
| `source-excerpts.txt` | The driver source ranges cited in `findings.md`, with line numbers, from tag 620.85.02. | `cite_source.sh` |
| `offset-max.txt` | The push-buffer arithmetic that makes `nvEvoMakeRoom` find zero free space forever, recomputed from the source defines. | `offset_max.py` |

## How the files were made (2026-12-30)

The incident boot was the previous boot (`-b -1`) when these were extracted: the current boot started 2026-12-30 19:11.
Boot offsets shift with every reboot. To re-run later, look up the boot with `journalctl --list-boots` and pass the new
offset. Times are local wall-clock as `journalctl` rendered them; the UTC offset and hostname are removed.

```bash
cd docs/evidence
python3 tools/extract_incident.py --boot -1 --since "2026-12-30 09:45:55" --until "2026-12-30 09:52:30" \
    > incident-2026-12-30-kernel.log
python3 tools/incident_timeline.py --boot -1 --since "2026-12-30 09:45:55" > incident-2026-12-30-timeline.txt
python3 tools/extract_compositor.py --boot -1 --since "2026-12-30 09:45:00" --until "2026-12-30 19:11" \
    > incident-2026-12-30-compositor.txt
python3 tools/drop_signature.py -91:0000:00:03.1 -86:0000:00:03.1 -76:0000:00:03.1 -67:0000:00:03.1 \
    -39:0000:00:03.1 -38:0000:00:03.1 -30:0000:00:03.1 \
    -53:0000:00:01.1:2026-11-11T15:09 -1:0000:00:01.1:2026-12-30T09:45 > drop-signatures.tsv
python3 tools/summarize_signatures.py drop-signatures.tsv > drop-signatures-summary.txt
python3 tools/extract_internal_drop_notes.py <private notebook dir> > internal-drop-2026-11-22.txt
bash tools/cite_source.sh <pristine 620.85.02 tree> > source-excerpts.txt
python3 tools/offset_max.py <pristine 620.85.02 tree> > offset-max.txt
bash tools/scan_private.sh        # must print "no hits" before anything here is published
```

The boots for `drop_signature.py` were found by scanning every retained boot for `Slot(0-2): Link Down` on the internal
GPU's root port 00:03.1 (7 boots). The two eGPU rows are the 2026-11-11 planned live unplug and the 2026-12-30 dock
power loss. The eGPU slot 00:01.1 also logs "Link Down" at every boot and plug-in while the USB4 tunnel comes up, so
those rows need a start time.

## Sanitizing

`tools/kjournal.py` holds the rules. It removes the hostname column and UTC offset. It replaces "Hardware name" values,
MAC addresses, USB serial numbers, GPU UUIDs, IPv4 addresses, the hostname and every term in the private terms file
with `<redacted>`. It replaces "Modules linked in" lists with one placeholder line. `extract_incident.py` also drops
lines from unrelated subsystems (Wi-Fi, input devices, USB device descriptors, audio, storage, Ethernet) and lists
how many it dropped, per source, in the file header. The private terms file is not in the repository (see
[`../CONTEXT.md`](../CONTEXT.md)); the tools refuse to run without it.

The register values, module build IDs and process names in the trace blocks are kept as logged. They identify the
build and the code path, not a person.

## Hardware names used in the docs

- **Test laptop:** AMD Strix Point with USB4. Internal **RTX 5070 Ti Laptop GPU** (10de:2f58) at 64:00.0 behind root
  port 00:03.1 (1022:150b).
- **eGPU:** **RTX 5090 Laptop GPU** (10de:2c18) in a USB4 eGPU dock with an **Intel JHL9480 Barlow Ridge** bridge
  (8086:5786). Path: 03:00.0 behind 02:00.0 and 01:00.0 (both 8086:5786), behind the AMD USB4 root port 00:01.1
  (1022:150a).
- Software at the incident: kernel 7.4.0 (CachyOS build for Fedora 45), NVIDIA open kernel modules 620.85.02,
  `nvidia_drm.modeset=1`, `nvidia_drm.fbdev=1`, KDE Plasma (KWin) on Wayland with the eGPU as the compositor's primary GPU.
