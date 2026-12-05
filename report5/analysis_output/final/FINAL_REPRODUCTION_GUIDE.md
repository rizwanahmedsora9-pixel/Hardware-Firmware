# Final reproduction guide

Run from repository root; archives contain earlier reproduction guides. Use only the original dump and source ZIP with hashes in `SHA256SUMS.txt`. Do not execute firmware natively or flash hardware.

```sh
sha256sum dump202611220912.abs AliSimulator_Repacked_Remote_App_Source.zip report{1,2,3,4}.zip
for n in 1 2 3 4; do unzip -t report$n.zip; done
mkdir -p /tmp/ali-investigation
unzip -q -o AliSimulator_Repacked_Remote_App_Source.zip -d /tmp/ali-investigation
python3 -m pip install --target /tmp/ali-investigation/deps unicorn==2.1.4 capstone==5.0.9 numpy==2.4.6 pillow==13.0.0
export PYTHONPATH=/tmp/ali-investigation/AliSimulator_Repacked_Remote_App/src:/tmp/ali-investigation/deps
python3 analysis_output/final/boot_copy_audit.py
python3 analysis_output/final/build_evidence.py
python3 analysis_output/final/create_tables.py
python3 analysis_output/final/buffer_patterns.py
python3 analysis_output/final/post_zero_probe.py --strict > analysis_output/final/strict_post_zero_console.txt 2>&1
python3 analysis_output/final/framebuffer_probe.py --strict > analysis_output/final/framebuffer_probe_console.txt 2>&1
python3 analysis_output/final/watchpoint_calibration.py > analysis_output/final/watchpoint_calibration.json
```

Actual commands were run in this order except `build_evidence.py` was rerun after the probe to generate tables. `post_zero_probe.py` uses the existing Phase 4 method and limits output to 20,000 post-loop callbacks; `framebuffer_probe.py` runs one bounded 100M-estimated-instruction strict observer. Fast mode timing, final PC and sampled output can vary. The probe copies no bytes to the original dump and changes no vendor instructions; hooks change execution conditions. `probe_initial_syntax_error.txt` records the initial failed launch before a typo in the new probe was corrected. The source bundle and original dump are not duplicated in the final archive; they remain in the repository and hashes are listed.

For the custom SDK, prior end-to-end commands and dependencies are recorded in `analysis_output/evidence/phase4/README_REPRODUCE.md` (also inside report4.zip); tests were not rerun during final audit. The report's source references are copied under `analysis_output/final/source_refs/`; the complete unmodified simulator source remains in the repository's source ZIP.
