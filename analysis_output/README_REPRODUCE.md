# Reproduction (bounded partial investigation)
Run from repository root on Linux with Python 3.11, unzip and pip. The source bundle has no `.git` metadata. The script writes output only under `analysis_output/` and never writes the input dump. It loads the source from a temporary extraction.

```sh
mkdir -p /tmp/ali-investigation
unzip -q -o AliSimulator_Repacked_Remote_App_Source.zip -d /tmp/ali-investigation
python3 -m pip install --target /tmp/ali-investigation/deps unicorn==2.1.4 capstone==5.0.9 numpy==2.4.6 pillow==13.0.0
PYTHONPATH=/tmp/ali-investigation/AliSimulator_Repacked_Remote_App/src:/tmp/ali-investigation/deps python3 analysis_output/investigate.py > analysis_output/console_capture.txt 2>&1
```

These commands were executed twice with the 30 million estimated-instruction budget. Compare `run_results.json`: PC, count, decoder tuple and guest hash, not timing or console ordering. The trace hook is removed after 500 instructions; fast-mode counts are estimates. The default simulator intentionally changes the emulated maincode CRC to NCRC, not the source file. No GUI or display capture was run. The CSV chunk table uses the simulator chain plus independent header/bounds calculations, not an independently implemented chain traversal.

The extracted `maincode_host.bin` is preserved in `report1.zip` rather than as a standalone tracked file (repository policy excludes binary blobs over 5 MB). Running the harness regenerates it locally.
