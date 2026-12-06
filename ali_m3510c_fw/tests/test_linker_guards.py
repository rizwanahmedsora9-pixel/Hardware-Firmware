#!/usr/bin/env python3
"""Exercise linker assertions using a zig cc toolchain, without hardware."""
import os
import shutil
import subprocess
import tempfile
from pathlib import Path


def find_zig() -> str:
    env = os.environ.get('ZIG')
    if env:
        return env
    on_path = shutil.which('zig')
    if on_path:
        return on_path
    try:
        import ziglang
        candidate = Path(ziglang.__file__).resolve().parent / 'zig'
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return str(candidate)
    except ImportError:
        pass
    raise SystemExit(
        'error: zig not found (install with: pip install -r requirements-pipeline.txt, '
        'or set ZIG=/path/to/zig)'
    )


root = Path(__file__).resolve().parents[1]
zig = find_zig()
flags = ['--target=mipsel-freestanding', '-march=mips32r2', '-mabi=32',
         '-msoft-float', '-mno-abicalls', '-fno-pic', '-G', '0']
cases = {
    'valid': ('.section .text.start,"ax"\n.globl _start\n_start: nop\n', None),
    'stack_overlap': ('.section .text.start,"ax"\n.globl _start\n_start: nop\n'
                      '.section .bss,"aw",@nobits\n.space 0x1bf0000\n',
                      'static RAM overlaps reserved stack'),
    'entry_offset': ('.section .text.start,"ax"\nnop\n.globl _start\n_start: nop\n',
                     '_start must be at the maincode load address'),
}
with tempfile.TemporaryDirectory() as td:
    for name, (source, expected) in cases.items():
        asm, obj, elf = (Path(td) / (name + ext) for ext in ('.S', '.o', '.elf'))
        asm.write_text(source)
        subprocess.run([zig, 'cc', *flags, '-c', str(asm), '-o', str(obj)], check=True)
        result = subprocess.run([zig, 'cc', *flags, '-nostdlib', '-fuse-ld=lld',
                                 '-Wl,-T,' + str(root / 'linker.ld'), '-Wl,-e,_start',
                                 str(obj), '-o', str(elf)], text=True, capture_output=True)
        if expected is None:
            assert result.returncode == 0, result.stderr
        else:
            assert result.returncode != 0 and expected in result.stderr, result.stderr
        print('PASS', name, 'accepted' if expected is None else 'rejected: ' + expected)
