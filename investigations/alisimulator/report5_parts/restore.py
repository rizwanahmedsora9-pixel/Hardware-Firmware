#!/usr/bin/env python3
"""Reassemble the final investigation archive and verify its SHA-256."""
import argparse
import hashlib
import os
import tempfile
from pathlib import Path

EXPECTED = '35c055be8a0c87afb5e8c053e45fa59f2502ea30a1b4a7833384ce9502958d09'
PARTS = ('report5.zip.part000', 'report5.zip.part001', 'report5.zip.part002')
folder = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--output', type=Path, default=folder.parent / 'report5.zip')
args = parser.parse_args()
output = args.output
if output.exists():
    with output.open('rb') as f:
        digest = hashlib.file_digest(f, 'sha256').hexdigest()
    if digest == EXPECTED:
        print(f'{output}: already present and verified ({digest})')
        raise SystemExit(0)
    raise SystemExit(f'refusing to overwrite existing file: {output}')
output.parent.mkdir(parents=True, exist_ok=True)
tmp = None
try:
    with tempfile.NamedTemporaryFile(dir=output.parent, prefix='.report5-', delete=False) as out:
        tmp = Path(out.name)
        h = hashlib.sha256()
        for name in PARTS:
            with (folder / name).open('rb') as part:
                for block in iter(lambda: part.read(1024 * 1024), b''):
                    h.update(block)
                    out.write(block)
    digest = h.hexdigest()
    if digest != EXPECTED:
        raise SystemExit(f'archive SHA-256 mismatch: {digest}')
    # Refuse to overwrite a file created after our initial check.
    os.link(tmp, output)
    tmp.unlink()
    tmp = None
    print(f'{output}: restored and verified ({digest})')
finally:
    if tmp is not None:
        tmp.unlink(missing_ok=True)
