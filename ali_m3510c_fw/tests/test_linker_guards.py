#!/usr/bin/env python3
"""Exercise linker assertions using a zig cc toolchain, without hardware."""
import os
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
zig = os.environ.get('ZIG', 'zig')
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
