#!/usr/bin/env python3
"""Bounded investigation; run from repo root after preparing PYTHONPATH as in README."""
import csv, hashlib, json, struct, traceback
from pathlib import Path
from chips.base import chunk_chain, maincode
from simulator import AliMipsSimulator
from unicorn import UC_HOOK_CODE
from unicorn.mips_const import UC_MIPS_REG_PC, UC_MIPS_REG_SP, UC_MIPS_REG_RA
from capstone import Cs, CS_ARCH_MIPS, CS_MODE_MIPS32, CS_MODE_LITTLE_ENDIAN
out=Path('analysis_output'); data=Path('dump202611220912.abs').read_bytes(); sha=lambda x:hashlib.sha256(x).hexdigest()
chain=chunk_chain(data)
with (out/'firmware_chunk_map.csv').open('w',newline='') as f:
 w=csv.writer(f); w.writerow(['index','offset','id','name','version','header_size','payload_offset','declared_length','available_payload_length','next_relative','crc_field','crc_validation','payload_end_exclusive','gap_before_next'])
 for i,(o,n,v) in enumerate(chain):
  cid,l,nxt,crc=struct.unpack_from('>IIII',data,o); end=o+128+l; avail=max(0,min(l,len(data)-o-128)); gap=(chain[i+1][0]-end) if i+1<len(chain) else ''
  w.writerow([i,hex(o),hex(cid),n,v,hex(128),hex(o+128),hex(l),hex(avail),hex(nxt),hex(crc),'NCRC: skipped' if crc==0x4e435243 else 'not verified',hex(end),hex(gap) if isinstance(gap,int) else gap])
mc=maincode(data); (out/'maincode_host.bin').write_bytes(mc)
summary={'firmware_sha256':sha(data),'host_maincode_size':len(mc),'host_maincode_sha256':sha(mc),'runs':{}}
for instrumented in (False,True):
 name='instrumented' if instrumented else 'baseline'; logs=[]; trace=[]; info={}
 try:
  sim=AliMipsSimulator(engine='unicorn', log_handler=lambda m: logs.append(str(m)))
  sim.loadFile('dump202611220912.abs')
  info.update(chip=type(sim.chip).__name__,chip_id=hex(sim.chip.chip_id),variant=hex(sim.chip.chip_variant),initial_pc=hex(sim.mu.reg_read(UC_MIPS_REG_PC)),initial_sp=hex(sim.mu.reg_read(UC_MIPS_REG_SP)),rom_crc=bytes(sim.rom_image[0x2200c:0x22010]).hex(),regions=[(hex(a),hex(b),p) for a,b,p in sim.mu.mem_regions()])
  src=bytes(sim.rom_image[:0x60000]); dst=bytes(sim.mu.mem_read(0x9fe00000,0x60000)); info.update(copy_source_sha256=sha(src),copy_destination_sha256=sha(dst),copy_equal=src==dst)
  if instrumented:
   cs=Cs(CS_ARCH_MIPS,CS_MODE_MIPS32|CS_MODE_LITTLE_ENDIAN)
   def hook(uc,pc,size,u):
    if len(trace)>=500:
     uc.hook_del(trace_hook); return
    raw=bytes(uc.mem_read(pc,size)); ins=list(cs.disasm(raw,pc)); trace.append([len(trace)+1,hex(pc),raw.hex(),(ins[0].mnemonic+' '+ins[0].op_str) if ins else 'undecoded',hex(uc.reg_read(UC_MIPS_REG_SP)),hex(uc.reg_read(UC_MIPS_REG_RA))])
   trace_hook=sim.mu.hook_add(UC_HOOK_CODE,hook)
  sim.run(max_instructions=30000000)
  info.update(final_pc=hex(sim.mu.reg_read(UC_MIPS_REG_PC)),instructions=sim.instruction_count,lzma_decodes=sim.lzma_decodes,stop_reason=str(sim._stop_reason))
  if sim.lzma_decodes:
   a=sim.lzma_decodes[-1]; guest=bytes(sim.mu.mem_read(a[2],a[3])); info.update(guest_output_sha256=sha(guest),guest_output_matches_host=guest==mc)
 except Exception:
  info['error']=traceback.format_exc()
 summary['runs'][name]=info
 (out/(name+'_raw.txt')).write_text('\n'.join(logs)+'\n'+info.get('error',''))
 if instrumented:
  with (out/'cpu_instruction_trace.csv').open('w',newline='') as f:
   w=csv.writer(f); w.writerow(['sequence','pc','raw_bytes','capstone_mips32_decode','sp','ra']); w.writerows(trace)
  with (out/'memory_map.csv').open('w',newline='') as f:
   w=csv.writer(f); w.writerow(['begin','end_inclusive','unicorn_permissions']); w.writerows(info.get('regions',[]))
(out/'run_results.json').write_text(json.dumps(summary,indent=2))
