#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."

sections=$(mktemp)
trap 'rm -f "$sections"' EXIT
python3 tests/T2/check-readers-test.py
python3 tests/T2/check-readers.py kernel-open/nvidia-drm > "$sections"

# The scanner emits only the C paths on which admission succeeded.
if grep -nE '\breturn\b' "$sections"; then
    echo "T2: return inside an active DRM reader section" >&2
    exit 1
fi
echo "T2: DRM reader sections are balanced"
