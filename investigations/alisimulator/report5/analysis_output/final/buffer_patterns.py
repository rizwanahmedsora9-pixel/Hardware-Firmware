#!/usr/bin/env python3
"""Byte statistics only; repeated words/blocks are not proof of structures."""
import collections,csv,lzma,struct
from pathlib import Path
raw=Path('dump202611220912.abs').read_bytes();out=Path('analysis_output/final/buffer_pattern_summary.csv')
streams=[('maincode',0x22080,0x2bc381),('commondata',0x21080,0x212af),('osd_string_nested',0x2c50bc,0x2d6ad9)]
with out.open('w',newline='') as f:
 w=csv.writer(f,lineterminator='\n');w.writerow(['stream','aligned_words','word_mips_kseg0_or_1_range','most_common_word_le','most_common_word_count','aligned_16byte_blocks','most_common_16byte_block','most_common_block_count','qualification'])
 for name,a,b in streams:
  data=lzma.decompress(raw[a:b],format=lzma.FORMAT_ALONE)
  words=collections.Counter(v[0] for v in struct.iter_unpack('<I',data[:len(data)//4*4])); blocks=collections.Counter(data[i:i+16] for i in range(0,len(data)-15,16))
  word,count=words.most_common(1)[0];block,n=blocks.most_common(1)[0]
  ptr=sum(v for x,v in words.items() if 0x80000000<=x<0xc0000000)
  w.writerow([name,len(data)//4,ptr,f'0x{word:08x}',count,len(data)//16,block.hex(),n,'numeric byte-pattern candidates only; no pointer or record semantics established'])
