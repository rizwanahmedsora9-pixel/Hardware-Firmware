#!/usr/bin/env python3
import csv
from pathlib import Path
p=Path('analysis_output/final')
def t(name,head,rows):
 with (p/name).open('w',newline='') as f:
  w=csv.writer(f,lineterminator='\n');w.writerow(head);w.writerows(rows)
t('simulator_memory_map.csv',['region','address','extent','evidence','status'],[
 ['RAM shared aliases','0x00000000 / 0x80000000 / 0xa0000000','model-dependent','source_refs/simulator.py:539-545','VERIFIED source'],
 ['boot SRAM physical / KSEG0 / KSEG1','0x1fe00000 / 0x9fe00000 / 0xbfe00000','0x100000','source_refs/chips/m3821.py:59-62,568-582','VERIFIED source'],
 ['boot copy destination','0x9fe00000','0x60000','source_refs/chips/m3821.py:597-609','VERIFIED source'],
 ['flash window','0xafc00000','model mirrored','source_refs/simulator.py _map_flash_mirror; phase3','VERIFIED simulator'],
 ['MMIO','0xb8000000','model ranges','source_refs/simulator.py:555-623','VERIFIED source']])
t('emulator_device_map.csv',['device','address','implementation','scope','status'],[
 ['GMA control','0xb8006300','chips/c3503.py:150-167; gma_capture.py:1-20','forced enable policy','VERIFIED model'],
 ['GMA head','0xb8006304','gma_capture.py:1-20','head chain','VERIFIED model'],
 ['GE command','0xb800a004','simulator.py:2355-2394; ge_m36f.py:118-160','host graphics and modeled interrupt','VERIFIED model'],
 ['UART','0xb8018300','simulator.py:586-587','modeled device','VERIFIED model'],
 ['IR','0xb8018100','simulator.py:615-617','modeled FIFO','VERIFIED model'],
 ['SPI','0xb8000098 / 0xb802e098','simulator.py:618-623','model command interface, not validated silicon','VERIFIED model'],
 ['interrupt controller','0xb8000030 / 0xb8000034','simulator.py:2350-2359','GE completion model','VERIFIED model']])
t('display_register_map.csv',['address','use','evidence','status'],[['0xb8006300','layer 0 control; simulator forces bit 0','source_refs/chips/c3503.py:150-167; phase3/display_initialization_trace.csv','VERIFIED simulator'],['0xb8006304','first region-head address','source_refs/gma_capture.py:1-20','VERIFIED simulator'],['0xb800a004','GE command','source_refs/simulator.py:2350-2394','VERIFIED simulator'],['0xb800a008','GE completion status','source_refs/simulator.py:2350-2371','VERIFIED simulator']])
t('osd_function_map.csv',['address','role','status','evidence'],[['UNKNOWN','vendor OSD drawing function','UNKNOWN','No verified guest function identity']])
t('display_function_candidates.csv',['address','role','status','evidence'],[['UNKNOWN','first display writer','UNKNOWN','CPU watchpoint produced zero callbacks; host GE can bypass it']])
t('crc_comparison_final.csv',['mode','main_crc_rom','startup_100k','zero_exit_a0','three_output_hashes','baseline_first_nonblack_estimate','baseline_final_pc','evidence'],[['default','4e435243','matches strict','0x80d4b278','match strict','85000000','0x801c2958','phase3/crc_comparison.md; phase4/default_zero_fill.json'],['strict','5bcd77fe','matches default','0x80d4b278','match default','95000000','0x801c2588','phase3/crc_comparison.md; phase4/strict_zero_fill.json']])
t('FINAL_MEMORY_MAP.csv',['region','range_or_address','classification','evidence'],[['vendor ROM file','0..0x400000 exclusive','VERIFIED','hashes.txt'],['vendor maincode output','0x80000200..0x80952318 exclusive','VERIFIED host HLE output','phase3/lzma_operations.csv'],['vendor zero-store callback addresses','0x80952318..0x80d4b278 exclusive','VERIFIED callbacks, reconstructed range','phase4/strict_zero_fill.json'],['vendor commondata output','0x80d89000 + 13778','VERIFIED host HLE output','phase3/lzma_operations.csv'],['vendor nested output','0x8113f000 + 443660','VERIFIED host HLE output','phase3/lzma_operations.csv'],['sampled display bitmap physical','0x018dea80','VERIFIED later emulator capture only','phase3/strict_device_result.json'],['custom SDK DMA allocation','0x81c00000..0x82000000 exclusive','VERIFIED project linker choice','ali_m3510c_fw/linker.ld:8-12'],['vendor BSS / task stacks','UNKNOWN','UNKNOWN','no vendor ELF section map']])
t('FINAL_COMPONENT_STATUS.csv',['component','status','detail','evidence'],[['Original dump identity','VERIFIED','4 MiB SHA-256 matches','phase4/hashes.txt'],['13 ABS linked records','VERIFIED','correct length measured after 16-byte prefix','abs_record_map.csv'],['Boot ROM emulation','VERIFIED','source-side copy/PC/SP','source_architecture_map.md'],['Maincode host decode and guest entry','VERIFIED','HLE writes then guest callback at entry','lzma_handover_final.csv; phase3 startup'],['Initial zero-fill','VERIFIED','pre-store callbacks and sequential invariant, not write trace','phase4/strict_zero_fill.json'],['Complete memory initialization','UNKNOWN','only bounded continuation','vendor_initialization_candidates.md'],['OSAL/tasks/scheduler','UNKNOWN','no validated identities','vendor_startup_callgraph.md'],['Display sample','VERIFIED','sampled emulator capture only','first_frame_evidence.md'],['First framebuffer write','UNKNOWN','CPU hook zero events; GE host writes unobserved','framebuffer_mapping.md'],['Custom SDK emulator tests','VERIFIED','7/7 stages, sidecar warnings','custom_sdk_test_matrix.csv'],['Physical board operation','NOT TESTED','user report not tied to image; no hardware access','KNOWN_UNKNOWNS.md']])
t('custom_sdk_test_matrix.csv',['area','method','result','evidence','limits'],[
 ['MIPS32r2/o32/little endian/soft float','LLVM flags and ELF checks','PASS','phase4/full_pipeline.log; ali_m3510c_fw/tools/build_llvm.sh','target configuration, not silicon'],
 ['entry/stack/DMA','static ELF and negative linker guards','PASS','phase4/linker_check.log; ali_m3510c_fw/linker.ld','stack reserve not measured'],
 ['host checks/tests','11 host suites','PASS','phase4/full_pipeline.log','host model'],
 ['flash bounds','ASan/UBSan host test','PASS','phase4/sanitizer.log','no hardware writes; write protocol unverified'],
 ['MIPS interpreter UI','in-repo interpreter scripted menu','PASS','phase4/full_pipeline.log','project model'],
 ['ABS strict boot / remote / display','AliSimulator','8/8 acceptance, 6 keys','phase4/custom_alisim_report.json','flash/front panel WARN; HLE; not physical'],
 ['OTA / flat / ABS packaging','pipeline generated files','PASS','phase4/full_pipeline.log; custom_abs_manifest.json','not certified safe to flash'],
 ['physical board','not performed','NOT TESTED','KNOWN_UNKNOWNS.md','user testimony not tied to image']])
