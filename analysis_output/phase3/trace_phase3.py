#!/usr/bin/env python3
"""Bounded vendor-only tracing. See README_REPRODUCE.md for limitations."""
import argparse,csv,hashlib,json,struct,traceback
from pathlib import Path
from capstone import Cs, CS_ARCH_MIPS, CS_MODE_MIPS32, CS_MODE_LITTLE_ENDIAN
from unicorn import UC_HOOK_CODE, UC_HOOK_MEM_WRITE
from unicorn.mips_const import UC_MIPS_REG_PC
from simulator import AliMipsSimulator

p=argparse.ArgumentParser(); p.add_argument('--strict',action='store_true'); p.add_argument('--budget',type=int,default=100_000_000); p.add_argument('--step',type=int,default=5_000_000); p.add_argument('--window',type=int,default=100_000); args=p.parse_args()
root=Path('analysis_output/phase3'); root.mkdir(parents=True,exist_ok=True)
mode='strict' if args.strict else 'default'; log=[]; uart=[]; decodes=[]; events=[]; mmio=[]; startup=[]; startup_writes=[]; captures=[]
sim=AliMipsSimulator(engine='unicorn',log_handler=lambda s:log.append(str(s))); sim.keep_main_crc=args.strict; sim.setSPIDump(False); sim.setI2CDump(False); sim.uart_callback=lambda c:uart.append(c)
orig=sim._hook_lzma
R=lambda uc,i:int(uc.reg_read(sim.gpr_map[i])); hx=lambda n:f'0x{n:08x}'
def decoder(uc,addr,size,user):
 before={str(i):hx(R(uc,i)) for i in (2,4,5,6,7,28,29,31)}; sp=R(uc,29)
 try: stack=bytes(uc.mem_read(sp+16,40)); words=list(struct.unpack('<10I',stack))
 except Exception: stack=b'';words=[]
 n=len(sim.lzma_decodes); orig(uc,addr,size,user)
 if len(sim.lzma_decodes)>n:
  entry,src,dst,length=sim.lzma_decodes[-1]; data=bytes(uc.mem_read(dst,length)); after={str(i):hx(R(uc,i)) for i in (2,4,5,6,7,28,29,31)}
  rec=dict(mode=mode,index=len(decodes)+1,entry=hx(entry),input=hx(src),output=hx(dst),output_bytes=length,sha256=hashlib.sha256(data).hexdigest(),ra=before['31'],before=before,after=after,pc_after=hx(uc.reg_read(UC_MIPS_REG_PC)),stack_words=[hx(x) for x in words],estimated_count=sim.instruction_count)
  # SDK 4.x signature has input/length/output/size in stack words 1..4.
  # Confirm the layout from the tuple, rather than guessing other APIs.
  if len(words)>=6 and words[1]==src and words[3]==dst:
   rec.update(abi='sdk4_stack',input_size_argument=words[2],output_capacity_argument=words[4],done_pointer=hx(words[5]),lc=int(before['6'],16),lp=int(before['7'],16),pb=words[0]);
   try: rec['done_value']=struct.unpack('<I',uc.mem_read(words[5],4))[0]
   except Exception: pass
  decodes.append(rec)
sim._hook_lzma=decoder
sim.loadFile('dump202611220912.abs')
entry_hook=None; trace_hook=None; write_hook=None
tracing=False
cs32=Cs(CS_ARCH_MIPS,CS_MODE_MIPS32|CS_MODE_LITTLE_ENDIAN); cache={}
def trace(uc,addr,size,_):
 global tracing
 if not tracing:
  if addr != 0x80000200: return
  tracing=True
  events.append({'event':'maincode_entry','pc':hx(addr),'count':sim.instruction_count,'sp':hx(R(uc,29)),'ra':hx(R(uc,31))})
 if len(startup)>=args.window: return
 raw=bytes(uc.mem_read(addr,size)); m16=bool(sim.is_mips16_mode()); key=(addr,raw,m16)
 if key not in cache:
  try:
   ins=[] if m16 else list(cs32.disasm(raw,addr)); cache[key]=(ins[0].mnemonic,ins[0].op_str) if ins else ('undecoded','')
  except Exception: cache[key]=('undecoded','')
 mnemonic,operands=cache[key]
 startup.append([len(startup)+1,hx(addr),raw.hex(),'MIPS16' if m16 else 'MIPS32',mnemonic,operands,*[hx(R(uc,i)) for i in (29,31,28,2,4,5,6,7)],sim.instruction_count])
def write(uc,access,addr,size,value,_):
 if tracing and len(startup)<args.window and len(startup_writes)<20000: startup_writes.append([len(startup),hx(uc.reg_read(UC_MIPS_REG_PC)),hx(addr),size,hx(value & 0xffffffff)])
trace_hook=sim.mu.hook_add(UC_HOOK_CODE,trace)
write_hook=sim.mu.hook_add(UC_HOOK_MEM_WRITE,write)
# Selected device writes only. PC in fast mode may be the translation-block start.
# Hook overhead can perturb simulator scheduling. Do not assert full MMIO coverage.
def devwrite(uc,access,addr,size,value,_):
 if len(mmio)>=30000: return
 off=addr & 0xffffff
 if not (off<0x200 or 0x6000<=off<0x7100 or 0x18000<=off<0x19000 or 0x2e000<=off<0x2e100): return
 handlers=sim._mmio_wr.get(off,[])
 names=[]
 for h in handlers:
  names.append(getattr(h,'__qualname__',str(h)))
 mmio.append([len(mmio)+1,sim.instruction_count,hx(uc.reg_read(UC_MIPS_REG_PC)),hx(addr),size,hx(value & 0xffffffff),'|'.join(names)])
mmio_hook=sim.mu.hook_add(UC_HOOK_MEM_WRITE,devwrite,begin=0xb8000000,end=0xb802e0ff)
def capture():
 img=sim.capture_screen(); nonblack=int(img.any(axis=2).sum()); item={'estimated_count':sim.instruction_count,'nonblack':nonblack,'pc':hx(sim.mu.reg_read(UC_MIPS_REG_PC)),'gma_ctrl':hx(int.from_bytes(sim._mmio_view[0x6300:0x6304],'little')),'gma_head':hx(int.from_bytes(sim._mmio_view[0x6304:0x6308],'little'))};captures.append(item)
 if len(captures)==1 or (nonblack and not any(c['nonblack'] for c in captures[:-1])):
  sim.capture_screen(str(root/(mode+('_first_sampled_nonblank.png' if nonblack else '_initial.png'))))
try:
 capture()
 while sim.instruction_count < args.budget:
  before=sim.instruction_count; sim.run(max_instructions=min(args.budget,before+args.step)); capture()
  if len(startup)>=args.window and trace_hook is not None:
   sim.mu.hook_del(trace_hook); trace_hook=None
   sim.mu.hook_del(write_hook); write_hook=None
  if sim.instruction_count<=before: events.append({'event':'no_progress'});break
except Exception: events.append({'event':'exception','traceback':traceback.format_exc()})
finally:
 result={'mode':mode,'budget':args.budget,'step':args.step,'firmware_sha256':hashlib.sha256(Path('dump202611220912.abs').read_bytes()).hexdigest(),'chip':type(sim.chip).__name__,'variant':hx(sim.chip.chip_variant),'estimated_count':sim.instruction_count,'final_pc':hx(sim.mu.reg_read(UC_MIPS_REG_PC)),'stop_reason':str(sim._stop_reason),'events':events,'decodes':decodes,'captures':captures,'startup_rows':len(startup),'startup_writes_recorded':len(startup_writes),'mmio_writes_recorded':len(mmio)}
 (root/(mode+'_result.json')).write_text(json.dumps(result,indent=2));(root/(mode+'_log.txt')).write_text('\n'.join(log));(root/(mode+'_uart.txt')).write_text(''.join(uart))
 for name,head,rows in [('_startup.csv',['seq','pc','raw','isa','mnemonic','operands','sp','ra','gp','v0','a0','a1','a2','a3','estimated_count'],startup),('_startup_writes.csv',['startup_seq','pc','address','size','value_low32'],startup_writes),('_device_writes.csv',['seq','estimated_count','pc_block_or_instruction','address','size','value_low32','handlers_at_start_offset'],mmio)]:
  with (root/(mode+name)).open('w',newline='') as f:
   w=csv.writer(f,lineterminator='\n');w.writerow(head);w.writerows(rows)
 print(json.dumps({k:v for k,v in result.items() if k not in ('decodes','captures')},indent=2))
