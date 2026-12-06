#!/usr/bin/env python3
"""Reproducible bounded source/static audit. Never executes firmware on the host."""
import ast,csv,hashlib,json,lzma,re,struct,zipfile,collections,math
from pathlib import Path
from capstone import Cs,CS_ARCH_MIPS,CS_MODE_MIPS32,CS_MODE_LITTLE_ENDIAN
D=Path('analysis_output/final'); S=Path('/tmp/ali-investigation/AliSimulator_Repacked_Remote_App/src'); raw=Path('dump202611220912.abs').read_bytes()
def sha(b):return hashlib.sha256(b).hexdigest()
def table(name,headers,rows):
 with (D/name).open('w',newline='') as f:
  w=csv.writer(f,lineterminator='\n');w.writerow(headers);w.writerows(rows)
# Read every archive member and hash the actual contents, including binaries.
rows=[]
for name in ['report1.zip','report2.zip','report3.zip','report4.zip']:
 with zipfile.ZipFile(name) as z:
  bad=z.testzip(); assert bad is None,(name,bad)
  for info in z.infolist():
   if info.is_dir():continue
   h=hashlib.sha256()
   with z.open(info) as f:
    for chunk in iter(lambda:f.read(1024*1024),b''):h.update(chunk)
   rows.append([name,info.filename,info.file_size,h.hexdigest()])
table('previous_archive_members.csv',['archive','member','bytes','sha256'],rows)
# Build exact definition line spans plus approximate name-based call-site index.
keywords=('loadfile','detect','matches','variant','chip_id','start','unicorn','lzma','rom_','sram','capture','gma','ge_','dma','mmio','poke','timer','irq','interrupt','hook_code','sync_hooks','run','flash','crc','screen','frame')
files=['simulator.py','chips/__init__.py','chips/base.py','chips/m3821.py','chips/c3505.py','chips/c3503.py','gma_capture.py','ge_m36f.py']
defs=[];calls=collections.defaultdict(set)
for file in files:
 text=(S/file).read_text(); tree=ast.parse(text)
 class V(ast.NodeVisitor):
  def __init__(self):self.stack=[]
  def visit_ClassDef(self,n):
   self.stack.append(n.name);self.generic_visit(n);self.stack.pop()
  def visit_FunctionDef(self,n):
   qual='.'.join(self.stack+[n.name]);
   local=[]
   for v in ast.walk(n):
    if isinstance(v,ast.Call):
     fn=v.func; name=fn.attr if isinstance(fn,ast.Attribute) else fn.id if isinstance(fn,ast.Name) else ''
     if name:local.append(name);calls[name].add(file+':'+qual)
   if any(k in (qual+' '+file).lower() for k in keywords):defs.append((file,qual,n.lineno,n.end_lineno,n.name,sorted(set(local))))
   self.stack.append(n.name);self.generic_visit(n);self.stack.pop()
 V().visit(tree)
table('source_function_index.csv',['file','qualified_function','start_line','end_line','possible_name_matched_callers','static_call_names','qualification'],[[f,q,a,b,'; '.join(sorted(calls[n])[:30]),'; '.join(c[:60]),'Static name matches may conflate unrelated functions; dynamic dispatch not resolved'] for f,q,a,b,n,c in defs])
streams=[('maincode',0x22080,0x2bc381,0x80000200),('commondata',0x21080,0x212af,0x80d89000),('osd_string_nested',0x2c50bc,0x2d6ad9,0x8113f000)]
bufs={};structs=[];stringrows=[]
for name,start,end,dest in streams:
 dec=lzma.LZMADecompressor(format=lzma.FORMAT_ALONE);b=dec.decompress(raw[start:end]);assert dec.eof and not dec.unused_data
 bufs[name]=b
 counts=collections.Counter(b);entropy=-sum((n/len(b))*math.log2(n/len(b)) for n in counts.values())
 structs.append([name,hex(start),hex(end),len(b),sha(b),b[:32].hex(),f'{entropy:.4f}',b.count(b'\0'), 'VERIFIED host decode; structure and semantics UNKNOWN'])
 for enc,pat in [('ascii',rb'[\x20-\x7e]{4,}'),('utf16le_ascii_subset',rb'(?:[\x20-\x7e]\x00){4,}'),('utf16be_ascii_subset',rb'(?:\x00[\x20-\x7e]){4,}')]:
  for m in re.finditer(pat,b):
   data=m.group();text=data.decode('ascii' if enc=='ascii' else 'utf-16le' if enc.endswith('le_ascii_subset') else 'utf-16be');stringrows.append([name,hex(m.start()),hex(dest+m.start()),enc,len(text),text[:512],len(text)>512])
table('decompressed_buffer_structure.csv',['stream','file_start','file_end_exclusive','output_size','sha256','first_32_bytes','entropy_bits_per_byte','zero_byte_count','evidence'],structs)
table('decompressed_buffer_strings.csv',['stream','offset','guest_address_if_loaded','encoding','characters','string_prefix','truncated'],stringrows)
refs=[];main=bufs['maincode']
for label,num in [('maincode',0x80000200),('commondata',0x80d89000),('osd_nested',0x8113f000)]:
 b=struct.pack('<I',num);pos=0
 while True:
  pos=main.find(b,pos)
  if pos<0:break
  refs.append([label,hex(num),hex(pos),hex(0x80000200+pos),'little-endian 32-bit byte match only; not proof of pointer or code reference']);pos+=1
table('buffer_address_pattern_hits.csv',['target','value','maincode_offset','maincode_guest_address','classification'],refs)
# Exact aligned 32-bit address occurrences for strings, not inferred LUI/ADDIU references.
string_targets={}
for stream,off,addr,encoding,length,text,truncated in stringrows:
 if stream == 'maincode' and encoding == 'ascii' and any(k in text.lower() for k in ('task','osal','sched','semaphore','mutex','message','timer','osd','font','display')):
  string_targets[int(addr,16)]=(text,off)
stringrefs=[]
for off in range(0,len(main)-3,4):
 value=struct.unpack_from('<I',main,off)[0]
 if value in string_targets:
  text,stroff=string_targets[value];stringrefs.append([hex(value),stroff,text,hex(off),hex(0x80000200+off),'aligned little-endian value match; code vs data and runtime reference UNKNOWN'])
table('vendor_string_reference_map.csv',['string_address','string_offset','string','matching_word_offset','matching_word_address','classification'],stringrefs)
# Complete MIPS32 call-site scan is constrained to observed runtime PCs; do not decode compressed data or MIPS16 as known functions.
trace=json.loads((D/'strict_post_zero.json').read_text())['post'];cs=Cs(CS_ARCH_MIPS,CS_MODE_MIPS32|CS_MODE_LITTLE_ENDIAN)
entries={}
for i,row in enumerate(trace):
 pc=int(row['pc'],16);ins=list(cs.disasm(bytes.fromhex(row['raw']),pc))
 if not ins:continue
 op=ins[0]
 if op.mnemonic in ('jal','jalr','bal','jr'):
  k=(pc,op.mnemonic,op.op_str)
  if k not in entries:
   nxt=trace[i+2]['pc'] if i+2<len(trace) else 'UNKNOWN'
   entries[k]=[hex(pc),op.mnemonic,op.op_str,nxt,row['ra'],row['a0'],row['a1'],1,'pre-instruction callback; post-delay callback candidate, no function identity']
  else:entries[k][7]+=1
table('vendor_function_map.csv',['call_or_return_pc','instruction','operands','callback_after_delay_candidate','ra_before','a0_before','a1_before','occurrences','evidence'],entries.values())
with (D/'post_zero_disassembly.csv').open('w',newline='') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['callback','pc','bytes','mnemonic','operands','a0','a1','ra'])
 for i,r in enumerate(trace):
  x=list(cs.disasm(bytes.fromhex(r['raw']),int(r['pc'],16)));w.writerow([i+1,r['pc'],r['raw'],x[0].mnemonic if x else 'UNKNOWN',x[0].op_str if x else '',r['a0'],r['a1'],r['ra']])
print('archive members',len(rows),'source definitions',len(defs),'string records',len(stringrows),'pointer-pattern hits',len(refs),'unique control transfer sites',len(entries),'post callbacks',len(trace))
