#!/usr/bin/env python3
"""Read-only vendor boot; bounded full-hook instruction observer. No RAM write hooks."""
import argparse,csv,json,hashlib,traceback
from pathlib import Path
from unicorn.mips_const import UC_MIPS_REG_PC
from simulator import AliMipsSimulator
p=argparse.ArgumentParser();p.add_argument('--strict',action='store_true');a=p.parse_args()
out=Path('analysis_output/final'); name='strict' if a.strict else 'default'
logs=[]; sim=AliMipsSimulator(engine='unicorn',log_handler=lambda s:logs.append(str(s)))
sim.keep_main_crc=a.strict;sim.setSPIDump(False);sim.setI2CDump(False);sim.loadFile('dump202611220912.abs');sim.stop_instr=0x80000200
state={'mode':name,'start':None,'end_exclusive':None,'count':0,'discontinuities':0,'final_a0':None,'final_a1':None,'exit_pc':None,'post':[],'errors':[]}
orig=sim._hook_code
hx=lambda n:f'0x{n:08x}'
def hook(uc,pc,size,data):
 a0=uc.reg_read(sim.gpr_map[4]);a1=uc.reg_read(sim.gpr_map[5])
 if pc in (0x80001220,0x80001224,0x80001228,0x8000122c):
  addr=a0+(pc-0x80001220)
  if state['start'] is None:state['start']=addr
  if state['end_exclusive'] is not None and addr != state['end_exclusive']:state['discontinuities']+=1
  state['end_exclusive']=addr+4;state['count']+=1
 elif state['count'] and not 0x80001220<=pc<=0x8000123c and len(state['post'])<20000:
  if state['exit_pc'] is None:state.update(exit_pc=hx(pc),final_a0=hx(a0),final_a1=hx(a1))
  state['post'].append({'pc':hx(pc),'raw':bytes(uc.mem_read(pc,size)).hex(),'a0':hx(a0),'a1':hx(a1),'ra':hx(uc.reg_read(sim.gpr_map[31]))})
  if len(state['post'])==20000:sim._external_stop=True;uc.emu_stop()
 return orig(uc,pc,size,data)
try:
 sim.run(max_instructions=70_000_000)
 if sim.mu.reg_read(UC_MIPS_REG_PC)!=0x80000200:raise RuntimeError('maincode entry not reached')
 sim.stop_instr=None;sim.hook_every_instruction=True;sim._hook_code=hook
 sim.run(max_instructions=sim.instruction_count+3_000_000)
except Exception:state['errors'].append(traceback.format_exc())
for k in ('start','end_exclusive'):
 if state[k] is not None:state[k]=hx(state[k])
state['final_pc']=hx(sim.mu.reg_read(UC_MIPS_REG_PC));state['stop_reason']=str(sim._stop_reason)
state['dump_sha256']=hashlib.sha256(Path('dump202611220912.abs').read_bytes()).hexdigest()
(out/(name+'_post_zero.json')).write_text(json.dumps(state,indent=2)+'\n');(out/(name+'_post_zero.log')).write_text('\n'.join(logs))
print(json.dumps(state,indent=2))
