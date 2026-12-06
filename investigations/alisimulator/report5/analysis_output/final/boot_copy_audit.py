#!/usr/bin/env python3
"""Compare emulator boot-copy bytes immediately after loading; no guest run."""
import hashlib,json
from pathlib import Path
from unicorn.mips_const import UC_MIPS_REG_PC,UC_MIPS_REG_SP
from simulator import AliMipsSimulator
raw=Path('dump202611220912.abs').read_bytes(); data={}; copies={}
for strict in (False,True):
 name='strict' if strict else 'default'
 s=AliMipsSimulator(engine='unicorn',log_handler=lambda _:None);s.keep_main_crc=strict;s.loadFile('dump202611220912.abs')
 boot=bytes(s.mu.mem_read(0x9fe00000,0x60000));copies[name]=boot
 data[name]={'family':type(s.chip).__name__,'chip_id':hex(s.chip.chip_id),'variant':hex(s.chip.chip_variant),'pc':hex(s.mu.reg_read(UC_MIPS_REG_PC)),'sp':hex(s.mu.reg_read(UC_MIPS_REG_SP)),'rom_crc_field':bytes(s.rom_image[0x2200c:0x22010]).hex(),'sram_sha256':hashlib.sha256(boot).hexdigest(),'sram_vs_original_byte_differences':sum(a!=b for a,b in zip(boot,raw[:len(boot)]))}
 data[name]['sram_equals_emulator_rom_prefix']=boot==bytes(s.rom_image[:len(boot)])
diffs=[{'offset':hex(i),'default':f'{a:02x}','strict':f'{b:02x}'} for i,(a,b) in enumerate(zip(copies['default'],copies['strict'])) if a!=b]
data['cross_mode_differences']=diffs
Path('analysis_output/final/boot_copy_audit.json').write_text(json.dumps(data,indent=2)+'\n');print(json.dumps(data,indent=2))
