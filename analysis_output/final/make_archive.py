#!/usr/bin/env python3
"""Create final standalone audit bundle. Prior reports are added byte-for-byte."""
import csv,hashlib,io,zipfile
from pathlib import Path
root=Path('.');d=root/'analysis_output/final'
entries={}
def add(path,arc):
 path=Path(path)
 if path.is_file():entries[arc]=path.read_bytes()
for p in sorted(d.rglob('*')):
 if p.is_file() and '__pycache__' not in p.parts and p.name not in ('ARTIFACT_INVENTORY.csv','SHA256SUMS.txt'):
  add(p,str(p))
for i in range(1,5):add(f'report{i}.zip',f'analysis_output/previous_reports/report{i}.zip')
for phase,names in {'phase3':['PHASE3_REPORT.md','README_REPRODUCE.md','crc_comparison.md','first_frame_evidence.md','unknowns_and_blockers.md','lzma_operations.csv','independent_streams.json','startup_comparison.json','strict_device_result.json','default_device_result.json','strict_baseline_result.json','default_baseline_result.json','display_initialization_trace.csv','strict_device_initial.png','strict_device_first_sampled_nonblank.png','default_device_first_sampled_nonblank.png','phase3_run.py','postprocess.py'], 'phase4':['PHASE4_REPORT.md','README_REPRODUCE.md','full_pipeline.log','linker_check.log','sanitizer.log','custom_alisim_report.json','custom_abs_manifest.json','strict_zero_fill.json','default_zero_fill.json','zero_fill_probe.py','unknowns_and_blockers.md','framebuffer_mapping.md','display_sequence.md','tool_versions.txt','hashes.txt']}.items():
 for name in names:add(f'analysis_output/{phase}/{name}',f'analysis_output/evidence/{phase}/{name}')
entries['FINAL_REPORT.md']=(d/'FINAL_REPORT.md').read_bytes()
entries['README.md']=b'''# Final investigation archive\n\nStart at FINAL_REPORT.md; the identical copy and all tables/scripts are in analysis_output/final/. Source excerpts are in final/source_refs/. Complete previous archives are preserved byte-for-byte in analysis_output/previous_reports/. Selected earlier traces, logs and screenshots are in analysis_output/evidence/phase3/ and phase4/; all other prior evidence remains inside the original reports. Paths written as phase3/ or phase4/ in the final documentation refer to those evidence folders or the corresponding complete prior archive.\n\nSHA256SUMS.txt hashes all archive files except itself; ARTIFACT_INVENTORY.csv lists files before the inventory and checksum manifests (avoiding self-reference). The original dump and complete simulator source ZIP are not duplicated; their hashes and repository names are in final/INPUT_HASHES.txt. They are needed for reproduction. Vendor firmware and custom SDK tests are distinct; no hardware flashing was performed.\n'''
# Explicitly list inventory/manifest exclusions to avoid impossible self-hashes.
inv=io.StringIO(newline='');w=csv.writer(inv,lineterminator='\n');w.writerow(['archive_path','bytes','sha256','category'])
for name,data in sorted(entries.items()):
 category='previous archive' if '/previous_reports/' in name else 'selected prior evidence' if '/evidence/' in name else 'source reference' if '/source_refs/' in name else 'final audit or navigation'
 w.writerow([name,len(data),hashlib.sha256(data).hexdigest(),category])
invvalue=inv.getvalue().encode();(d/'ARTIFACT_INVENTORY.csv').write_bytes(invvalue);entries['analysis_output/final/ARTIFACT_INVENTORY.csv']=invvalue
hashes=''.join(f'{hashlib.sha256(v).hexdigest()}  {k}\n' for k,v in sorted(entries.items())).encode()
(d/'SHA256SUMS.txt').write_bytes(hashes);entries['analysis_output/final/SHA256SUMS.txt']=hashes
with zipfile.ZipFile('report5.zip','w',compression=zipfile.ZIP_DEFLATED,compresslevel=9,allowZip64=True) as z:
 for name,b in sorted(entries.items()):z.writestr(name,b,compress_type=zipfile.ZIP_STORED if name.endswith('.zip') else zipfile.ZIP_DEFLATED)
print('archive members:',len(entries))
