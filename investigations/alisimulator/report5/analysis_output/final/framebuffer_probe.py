#!/usr/bin/env python3
"""Original dump only; minimally instrumented or simulator full-hook startup window."""
import argparse,csv,hashlib,json,struct,traceback
from pathlib import Path
from capstone import Cs,CS_ARCH_MIPS,CS_MODE_MIPS32,CS_MODE_LITTLE_ENDIAN
from unicorn.mips_const import UC_MIPS_REG_PC
from unicorn import UC_MEM_WRITE, UC_HOOK_MEM_WRITE
from simulator import AliMipsSimulator
from mips16_decoder import MIPS16Decoder

arg=argparse.ArgumentParser();arg.add_argument('--strict',action='store_true');arg.add_argument('--device',action='store_true');arg.add_argument('--startup',action='store_true');arg.add_argument('--budget',type=int,default=100_000_000);arg.add_argument('--window',type=int,default=100_000);arg.add_argument('--step',type=int,default=5_000_000); a=arg.parse_args()
out=Path('analysis_output/final'); mode=('strict' if a.strict else 'default')+('_device' if a.device else '_startup' if a.startup else '_baseline'); logs=[];uart=[];ops=[]; rows=[];captures=[];errors=[]; device=[]
sim=AliMipsSimulator(engine='unicorn',log_handler=lambda s:logs.append(str(s)));sim.keep_main_crc=a.strict;sim.setSPIDump(False);sim.setI2CDump(False);sim.uart_callback=lambda c:uart.append(c)
orig_lzma=sim._hook_lzma
R=lambda uc,i:int(uc.reg_read(sim.gpr_map[i]));hx=lambda x:f'0x{x:08x}'
def decoder(uc,addr,size,user):
 before={str(i):hx(R(uc,i)) for i in (2,4,5,6,7,28,29,31)};sp=R(uc,29)
 try: words=list(struct.unpack('<10I',bytes(uc.mem_read(sp+16,40))))
 except Exception: words=[]
 n=len(sim.lzma_decodes);orig_lzma(uc,addr,size,user)
 if len(sim.lzma_decodes)>n:
  entry,src,dst,length=sim.lzma_decodes[-1]; data=bytes(uc.mem_read(dst,length))
  item={'index':len(ops)+1,'entry':hx(entry),'input':hx(src),'output':hx(dst),'output_bytes':length,'sha256':hashlib.sha256(data).hexdigest(),'before':before,'after':{str(i):hx(R(uc,i)) for i in (2,4,5,6,7,28,29,31)},'return_address':before['31'],'pc_after':hx(uc.reg_read(UC_MIPS_REG_PC)),'stack_words':[hx(x) for x in words],'estimated_count':sim.instruction_count}
  if len(words)>=6 and words[1]==src and words[3]==dst:
   item.update(abi='sdk4_stack',input_size_argument=words[2],output_capacity=words[4],done_pointer=hx(words[5]),lc=int(before['6'],16),lp=int(before['7'],16),pb=words[0])
   try:item['done_value']=struct.unpack('<I',uc.mem_read(words[5],4))[0]
   except Exception:pass
  # Compare the guest raw stream to independently decoded container streams.
  # The sizes are discovered from a complete FORMAT_ALONE EOF in the file;
  # they are not the SDK input-size argument (which is 32 MiB in this image).
  known={0x80000200:(0x2208d,2728692),0x80d89000:(0x2108d,546),0x8113f000:(0x2c50c9,72208)}
  if dst in known:
   file_off, raw_len=known[dst]
   try:
    guest=bytes(uc.mem_read(src,raw_len)); file=Path('dump202611220912.abs').read_bytes()[file_off:file_off+raw_len]
    item.update(guest_input_sha256=hashlib.sha256(guest).hexdigest(),input_file_offset=hx(file_off),input_comparison_bytes=raw_len,input_matches_file=guest==file)
   except Exception as exc:item['input_comparison_error']=str(exc)
  ops.append(item)
sim._hook_lzma=decoder
sim.loadFile('dump202611220912.abs')
# One bounded exploratory watchpoint on the bitmap from the *later* Phase 3 sample.
# Aliases and CPU events only; host-side GE writes may bypass Unicorn hooks.
watched=[]
def watch(uc,access,addr,size,value,data):
 if len(watched)<2000:
  watched.append({'address':hx(addr),'size':size,'value':hx(value & 0xffffffff),'pc':hx(uc.reg_read(UC_MIPS_REG_PC)),'count':sim.instruction_count})
for base in (0x018dea80,0x818dea80,0xa18dea80):
 sim.mu.hook_add(UC_HOOK_MEM_WRITE,watch,begin=base,end=base+0x1c2000-1)
initial_crc=bytes(sim.rom_image[0x2200c:0x22010]).hex()
if a.device:
 quotas={}
 def observe(uc,access,addr,size,value,data):
  offset=addr & 0xffffff
  group = ('core' if offset<0x200 else 'display' if 0x6000<=offset<0x7100 else 'uart_irq' if 0x18000<=offset<0x19000 else 'i2c_spi' if 0x2e000<=offset<0x2e100 else 'ge')
  quotas[group]=quotas.get(group,0)+1
  if quotas[group]>3000:return
  table=sim._mmio_wr if access==UC_MEM_WRITE else sim._mmio_rd
  names='|'.join(getattr(h,'__qualname__',str(h)) for h in table.get(offset,[]))
  device.append([len(device)+1,group,'write' if access==UC_MEM_WRITE else 'read',sim.instruction_count,hx(uc.reg_read(UC_MIPS_REG_PC)),hx(addr),size,hx(value & 0xffffffff),names])
 for low,high in ((0,0x1ff),(0x6000,0x70ff),(0xa000,0xa0ff),(0x18000,0x18fff),(0x2e000,0x2e0ff)):
  for kind in ('read','write'):sim.add_mmio_hook(kind,observe,low,high)
cs=Cs(CS_ARCH_MIPS,CS_MODE_MIPS32|CS_MODE_LITTLE_ENDIAN); cache={}
orig_code=sim._hook_code
def trace(uc,addr,size,data):
 if len(rows)<a.window:
  raw=bytes(uc.mem_read(addr,size)); is16=(size==2 or sim._cur_m16);key=(addr,raw,is16)
  if key not in cache:
   try:
    if is16: cache[key]=MIPS16Decoder.decode(raw,addr)
    else:
     ins=list(cs.disasm(raw,addr));cache[key]=(ins[0].mnemonic,ins[0].op_str) if ins else ('undecoded','')
   except Exception:cache[key]=('undecoded','')
  mnemonic,operands=cache[key]
  rows.append([len(rows)+1,hx(addr),raw.hex(),'MIPS16' if is16 else 'MIPS32',mnemonic,operands,*[hx(R(uc,i)) for i in (29,31,28,2,4,5,6,7)],sim.instruction_count])
 return orig_code(uc,addr,size,data)
def capture():
 im=sim.capture_screen(); count=int(im.any(axis=2).sum()); x={'estimated_count':sim.instruction_count,'pc':hx(sim.mu.reg_read(UC_MIPS_REG_PC)),'nonblack':count,'gma_ctrl':hx(int.from_bytes(sim._mmio_view[0x6300:0x6304],'little')),'gma_head':hx(int.from_bytes(sim._mmio_view[0x6304:0x6308],'little'))}
 if count and x['gma_head'] != '0x00000000':
  head=int(x['gma_head'],16)&0x1fffffff
  if head+40 <= sim.ram_size:
   hw=struct.unpack('<10I',bytes(sim._ram_view[head:head+40]))
   x['gma_head_words']=[hx(i) for i in hw]
 captures.append(x)
 if len(captures)==1 or (count and not any(y['nonblack'] for y in captures[:-1])):
  name=mode+('_first_sampled_nonblank.png' if count else '_initial.png');sim.capture_screen(str(out/name));x['screenshot']=name
try:
 capture()
 if a.startup:sim.stop_instr=0x80000200
 while sim.instruction_count<a.budget:
  old=sim.instruction_count;sim.run(max_instructions=min(a.budget,old+a.step));capture()
  if a.startup and sim.mu.reg_read(UC_MIPS_REG_PC)==0x80000200:
   sim.stop_instr=None;sim.hook_every_instruction=True;sim._hook_code=trace
   start=sim.instruction_count
   sim.run(max_instructions=start+a.window)
   break
  if sim.instruction_count<=old:break
except Exception:errors.append(traceback.format_exc())
res={'mode':mode,'input_sha256':hashlib.sha256(Path('dump202611220912.abs').read_bytes()).hexdigest(),'chip':type(sim.chip).__name__,'variant':hx(sim.chip.chip_variant),'initial_crc':initial_crc,'budget':a.budget,'sample_step':a.step,'count':sim.instruction_count,'final_pc':hx(sim.mu.reg_read(UC_MIPS_REG_PC)),'stop_reason':str(sim._stop_reason),'ops':ops,'captures':captures,'startup_rows':len(rows),'errors':errors,'watched_cpu_writes':watched,'watched_range_bytes':0x1c2000}
(out/(mode+'_result.json')).write_text(json.dumps(res,indent=2));(out/(mode+'_log.txt')).write_text('\n'.join(logs));(out/(mode+'_uart.txt')).write_text(''.join(uart))
if a.device:
 with (out/(mode+'_registers.csv')).open('w',newline='') as f:
  w=csv.writer(f,lineterminator='\n');w.writerow(['seq','group','direction','estimated_count','pc_block_or_instruction','address','size','value_low32','handlers_at_offset']);w.writerows(device)
if a.startup:
 with (out/(mode+'_instructions.csv')).open('w',newline='') as f:
  w=csv.writer(f,lineterminator='\n');w.writerow(['seq','pc','raw','isa','mnemonic','operands','sp','ra','gp','v0','a0','a1','a2','a3','count']);w.writerows(rows)
print(json.dumps({k:v for k,v in res.items() if k not in ('ops','captures')},indent=2))
