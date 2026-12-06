#!/usr/bin/env python3
"""Synthetic isolated Unicorn MIPS stores to test RAM hook mechanics; not vendor code."""
import json,struct
from unicorn import UC_HOOK_MEM_WRITE
from unicorn.mips_const import UC_MIPS_REG_A0,UC_MIPS_REG_PC
from simulator import AliMipsSimulator
s=AliMipsSimulator(engine='unicorn',log_handler=lambda _:None)
rows=[]
def watch(uc,access,addr,size,value,user):rows.append({'address':hex(addr),'size':size,'value':hex(value),'pc':hex(uc.reg_read(UC_MIPS_REG_PC))})
for base in (0x018dea80,0x818dea80,0xa18dea80):s.mu.hook_add(UC_HOOK_MEM_WRITE,watch,begin=base,end=base+0x1c2000-1)
# addiu t0,zero,42 ; sw t0,0(a0); nop
s.poke(0x80010000,struct.pack('<III',0x2408002a,0xac880000,0))
for addr in (0x018dea80,0x818dea80,0xa18dea80):
 s.mu.reg_write(UC_MIPS_REG_A0,addr);s.mu.emu_start(0x80010000,0x80010008,count=2)
print(json.dumps({'events':rows,'expected_stores':3,'note':'isolated synthetic CPU stores only; does not calibrate host GE writes or dynamic bitmap allocation'},indent=2))
