#!/usr/bin/env python3
"""Regenerate compact evidence tables and the reconstructed store-address list."""
import csv,json,lzma,hashlib,re
from pathlib import Path
out=Path('analysis_output/phase4');dump=Path('dump202611220912.abs').read_bytes()
s=json.loads((out/'strict_zero_fill.json').read_text());d=json.loads((out/'default_zero_fill.json').read_text())
for k in ('start','end_exclusive','count','discontinuities','final_a0','final_a1','exit_pc'):
 assert s[k]==d[k],k
assert s['start']=='0x80952318' and s['end_exclusive']=='0x80d4b278' and s['count']==1041368 and s['discontinuities']==0
with (out/'memory_initialization.csv').open('w',newline='') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['address_reconstructed','value'])
 # The probe checked every pre-store address for sequential continuity but did not
 # retain every row. Regeneration is exact only under the recorded invariant.
 for i in range(s['count']):w.writerow([f'{int(s["start"],16)+4*i:08x}','00000000'])
with (out/'post_zero_instructions.csv').open('w',newline='') as f:
 w=csv.DictWriter(f,fieldnames=['mode','pc','raw','a0','a1','ra'],lineterminator='\n');w.writeheader()
 for mode,data in [('strict',s),('default',d)]:
  for row in data['post']:w.writerow(dict(mode=mode,**row))
with (out/'decompressed_buffer_usage.csv').open('w',newline='') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['stream','guest_destination','host_decoded_bytes','sha256','printable_ascii_sequences_4plus','first_guest_read','first_guest_write','classification'])
 for name,start,end,dst in [('maincode',0x22080,0x2bc381,'0x80000200'),('commondata',0x21080,0x212af,'0x80d89000'),('osd_string_nested',0x2c50bc,0x2d6ad9,'0x8113f000')]:
  dec=lzma.LZMADecompressor(format=lzma.FORMAT_ALONE);data=dec.decompress(dump[start:end]);assert dec.eof and not dec.unused_data
  w.writerow([name,dst,len(data),hashlib.sha256(data).hexdigest(),len(re.findall(rb'[\x20-\x7e]{4,}',data)),'UNKNOWN','UNKNOWN','host file decode only; not guest usage'])
for name,cols in {'osal_function_candidates':['address','caller','entry','return','arguments','registers','writes','confidence','evidence'], 'task_creation_trace':['address','caller','entry','return','arguments','registers','writes','confidence','evidence'], 'scheduler_trace':['address','caller','entry','return','arguments','registers','writes','confidence','evidence'], 'first_framebuffer_writes':['pc','instruction','address','value','task','count','confidence','evidence'], 'display_first_write_trace':['pc','instruction','address','value','task','count','confidence','evidence'], 'osd_function_candidates':['address','caller','role','confidence','evidence']}.items():
 with (out/(name+'.csv')).open('w',newline='') as f:csv.writer(f,lineterminator='\n').writerow(cols)
