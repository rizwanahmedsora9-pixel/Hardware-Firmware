#!/usr/bin/env python3
"""Generate derived CSVs from phase3_run.py outputs and independently decode sections."""
import csv,hashlib,json,lzma,shutil,struct
from pathlib import Path
p=Path('analysis_output/phase3'); dump=Path('dump202611220912.abs').read_bytes()
streams=[]
for name,start,end in [('maincode',0x22080,0x2bc381),('commondata',0x21080,0x212af),('osd_string nested',0x2c50bc,0x2d6ad9)]:
 data=dump[start:end];d=lzma.LZMADecompressor(lzma.FORMAT_ALONE); res=d.decompress(data)
 streams.append(dict(name=name,start=hex(start),end=hex(end),alone_bytes=len(data)-len(d.unused_data),raw_bytes=len(data)-len(d.unused_data)-13,eof=d.eof,unused=len(d.unused_data),output_bytes=len(res),sha256=hashlib.sha256(res).hexdigest()))
(p/'independent_streams.json').write_text(json.dumps(streams,indent=2))
source=p/'strict_startup_instructions.csv'; target=p/'maincode_startup_trace.csv'
if source.exists():source.replace(target)
with target.open() as f: strict=list(csv.DictReader(f))
with (p/'default_startup_instructions.csv').open() as f: default=list(csv.DictReader(f))
cols=['pc','raw','isa','mnemonic','operands','sp','ra','gp','v0','a0','a1','a2','a3'];diff=[i+1 for i,(x,y) in enumerate(zip(strict,default)) if any(x[c]!=y[c] for c in cols)]
(p/'startup_comparison.json').write_text(json.dumps(dict(strict_rows=len(strict),default_rows=len(default),compared_fields=cols,difference_count=len(diff),first_difference=diff[:10]),indent=2))
with (p/'maincode_function_transitions.csv').open('w',newline='') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['trace_seq','pc','raw','mnemonic','operands','sp','ra','note'])
 for x in strict:
  if x['mnemonic'] in ('j','jal','jalr','jr','jalx','eret','deret','syscall','break'):
   w.writerow([x['seq'],x['pc'],x['raw'],x['mnemonic'],x['operands'],x['sp'],x['ra'],'instruction callback, before execution; dynamic target not independently captured'])
with (p/'lzma_operations.csv').open('w',newline='') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['mode','index','decoder_entry','input','output','output_bytes','output_sha256','return_address','pc_after_hook','input_size_argument','exact_raw_length_from_file_eof','guest_input_matches_file','lc','lp','pb','guest_v0_after','done_value','event_estimated_count'])
 for mode in ('default_device','strict_device'):
  d=json.loads((p/(mode+'_result.json')).read_text())
  for x in d['ops']:
   w.writerow([mode,x['index'],x['entry'],x['input'],x['output'],x['output_bytes'],x['sha256'],x['return_address'],x['pc_after'],x.get('input_size_argument',''),x.get('input_comparison_bytes',''),x.get('input_matches_file',''),x.get('lc',''),x.get('lp',''),x.get('pb',''),x['after']['2'],x.get('done_value',''),x['estimated_count']])
with (p/'device_register_trace.csv').open('w',newline='') as f:
 writer=None
 for mode in ('default_device','strict_device'):
  with (p/(mode+'_registers.csv')).open() as source:
   r=csv.DictReader(source)
   if writer is None:
    writer=csv.DictWriter(f,fieldnames=['mode']+r.fieldnames,lineterminator='\n');writer.writeheader()
   for row in r:writer.writerow({'mode':mode,**row})
with (p/'display_initialization_trace.csv').open('w',newline='') as f:
 writer=None
 for mode in ('default_device','strict_device'):
  with (p/(mode+'_registers.csv')).open() as source:
   r=csv.DictReader(source)
   if writer is None:
    writer=csv.DictWriter(f,fieldnames=['mode']+r.fieldnames,lineterminator='\n');writer.writeheader()
   for row in r:
    if row['group'] in ('display','ge') and row['direction']=='write':writer.writerow({'mode':mode,**row})
print(json.dumps({'streams':streams,'startup_difference_count':len(diff)},indent=2))
