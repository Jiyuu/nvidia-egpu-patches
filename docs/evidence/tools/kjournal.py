#!/usr/bin/env python3
"""Shared helpers: read `journalctl -o short-iso` output and sanitize it for publication.

Sanitizing rules (the repository is public):
- the hostname column is removed;
- the UTC offset is removed (times stay local wall-clock, as journalctl rendered them);
- "Hardware name:" values, MAC addresses, USB serial numbers, GPU UUIDs and IPv4 addresses are
  replaced with <redacted>;
- the machine's hostname (read at run time) and every term in the private terms file are replaced
  with <redacted>. The terms file holds brand/model strings and machine names; it is NOT published.
  Location: $PRIVATE_TERMS_FILE, default <repo>/private/terms.txt (gitignored). One case-insensitive
  regex per line, '#' starts a comment. See docs/CONTEXT.md.
- "Modules linked in:" lists and their continuation lines are replaced by one placeholder line.
"""
import os
import re
import socket
import subprocess
import sys

LINE_RE = re.compile(r'^(?P<ts>\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d)(?:[.,]\d+)?(?:[+-]\d\d:?\d\d|Z)?\s+\S+\s+(?P<ident>[^:]+?):\s?(?P<msg>.*)$')

REPO = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..'))
TERMS_FILE = os.environ.get('PRIVATE_TERMS_FILE', os.path.join(REPO, 'private', 'terms.txt'))

REDACTIONS = [
    (re.compile(r'(Hardware name:).*'), r'\1 <redacted>'),
    (re.compile(r'GPU-[0-9a-fA-F]{8}-[0-9a-fA-F-]{27}'), '<redacted>'),
    (re.compile(r'\b[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\b'), '<redacted>'),
    (re.compile(r'\b(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}\b'), '<redacted>'),
    (re.compile(r'(SerialNumber:)\s*\S+'), r'\1 <redacted>'),
    (re.compile(r'(?i)(serial number(?: is)?:?)\s*[^\s.]+'), r'\1 <redacted>'),
    (re.compile(r'\b(?:\d{1,3}\.){3}\d{1,3}\b'), '<redacted>'),
]


def _private_terms():
    terms = []
    host = socket.gethostname()
    if host:
        terms.append(re.escape(host))
    try:
        with open(TERMS_FILE, encoding='utf-8') as f:
            terms += [t.strip() for t in f if t.strip() and not t.lstrip().startswith('#')]
    except FileNotFoundError:
        sys.exit(f'kjournal: private terms file not found: {TERMS_FILE} (see docs/CONTEXT.md); refusing to run '
                 'without it, because the output would not be fully sanitized')
    return terms


REDACTIONS += [(re.compile(r'(?i)\b(?:' + t + r')\b'), '<redacted>') for t in _private_terms()]


def run_journal(boot, since=None, until=None, kernel=True, grep=None):
    cmd = ['journalctl', '-b', str(boot), '--no-pager', '-o', 'short-iso']
    if kernel:
        cmd.append('-k')
    if since:
        cmd += ['--since', since]
    if until:
        cmd += ['--until', until]
    if grep:
        cmd += ['-g', grep]
    out = subprocess.run(cmd, capture_output=True, text=True, check=False).stdout
    return out.splitlines()


def parse(lines):
    """Yield (ts, ident, msg) for each journal line.

    Continuation lines of a multi-line message (indented, no timestamp) are yielded with the
    previous line's timestamp and source; any other unparsable line is skipped.
    """
    prev = None
    for raw in lines:
        m = LINE_RE.match(raw)
        if m:
            prev = (m.group('ts'), m.group('ident'))
            yield m.group('ts'), m.group('ident'), m.group('msg')
        elif prev and raw[:1].isspace() and raw.strip():
            yield prev[0], prev[1], raw.strip()


def redact(msg):
    for rx, rep in REDACTIONS:
        msg = rx.sub(rep, msg)
    return msg


def shape(msg):
    """Normalize a message so that repeats with different numbers count as one shape."""
    s = re.sub(r'0x[0-9a-fA-F]+', 'X', msg)
    s = re.sub(r'\b[0-9a-fA-F]{8,}\b', 'H', s)
    s = re.sub(r'\d+', 'N', s)
    return s.strip()
