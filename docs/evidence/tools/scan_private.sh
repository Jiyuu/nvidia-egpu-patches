#!/bin/bash
# Scan files for personal or machine-identifying data before publishing.
# Usage: scan_private.sh [PATH ...]   (default: the docs/ directory of this repository)
# Exit status: 0 = no hits, 1 = hits found (printed as file:line:text), 2 = setup error.
#
# Built-in patterns: home paths, "@" (see below), GPU UUIDs, IPv4 and MAC addresses, the hostname and
# user name of the machine running the scan. Machine nicknames, brand/model strings and other private
# words come from the private terms file ($PRIVATE_TERMS_FILE, default <repo>/private/terms.txt,
# gitignored), so this public script does not itself publish them. See docs/CONTEXT.md.
#
# "@": every line with "@" is a hit, except the driver's own assertion format "@ file.c:NNN" and the
# RM message "@vaddr=" (both are verbatim NVIDIA log text in the evidence files). This script itself is
# excluded from the "@" rule only (bash uses "$@" and "${array[@]}").
set -u
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
terms=${PRIVATE_TERMS_FILE:-$root/private/terms.txt}
paths=("$@"); [ ${#paths[@]} -eq 0 ] && paths=("$root/docs")
[ -r "$terms" ] || { echo "scan_private: private terms file missing: $terms" >&2; exit 2; }
host=$(hostname 2>/dev/null || true)
user=$(id -un 2>/dev/null || true)
pats=(
  "$HOME/" '/home/[a-z_][a-z0-9_-]*/'
  'GPU-[0-9a-fA-F]{8}-'
  '\b([0-9]{1,3}\.){3}[0-9]{1,3}\b'
  '\b([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}\b'
)
[ -n "$host" ] && pats+=("$host")
[ ${#user} -ge 4 ] && pats+=("\\b$user\\b")
while IFS= read -r t; do
  t=${t%%#*}; t=$(echo "$t" | sed 's/[[:space:]]*$//; s/^[[:space:]]*//')
  [ -n "$t" ] && pats+=("\\b($t)\\b")
done < "$terms"
hits=0
for p in "${pats[@]}"; do
  out=$(grep -rniEI -e "$p" "${paths[@]}" 2>/dev/null)
  if [ -n "$out" ]; then echo "== pattern #$(printf '%s\n' "${pats[@]}" | grep -nxF -- "$p" | cut -d: -f1)"; echo "$out"; hits=1; fi
done
at=$(grep -rnI --exclude=scan_private.sh '@' "${paths[@]}" 2>/dev/null \
     | sed -E 's/@ [A-Za-z0-9_]+\.c:([0-9]+|N)//g; s/@vaddr=//g' | grep '@')
if [ -n "$at" ]; then echo '== pattern: @'; echo "$at"; hits=1; fi
[ $hits -eq 0 ] && echo "scan_private: no hits (${#pats[@]} patterns + '@' rule) in: ${paths[*]#$root/}"
exit $hits
