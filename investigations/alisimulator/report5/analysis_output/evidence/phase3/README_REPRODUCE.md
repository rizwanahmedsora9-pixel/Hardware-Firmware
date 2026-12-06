# Reproduction and artifact index

Run from the repository root on Linux/Python 3.11. The dump is read-only; this instrumentation does not edit simulator source or firmware. It uses monkey-patched callbacks inside its own Python process. Output is written under `analysis_output/phase3/`. **These commands were run in this session**; the final probe implementation adds a guest/file byte comparison in device runs. Counts, final PCs and nonblack sample times can vary due to fast-mode timing and observer overhead. Do not use exact final PC as a determinism assertion.

```sh
mkdir -p /tmp/ali-investigation
unzip -q -o AliSimulator_Repacked_Remote_App_Source.zip -d /tmp/ali-investigation
python3 -m pip install --target /tmp/ali-investigation/deps unicorn==2.1.4 capstone==5.0.9 numpy==2.4.6 pillow==13.0.0
export PYTHONPATH=/tmp/ali-investigation/AliSimulator_Repacked_Remote_App/src:/tmp/ali-investigation/deps
python3 analysis_output/phase3/phase3_run.py --startup > analysis_output/phase3/default_startup_console.txt 2>&1
python3 analysis_output/phase3/phase3_run.py --strict --startup > analysis_output/phase3/strict_startup_console.txt 2>&1
python3 analysis_output/phase3/phase3_run.py > analysis_output/phase3/default_baseline_console.txt 2>&1
python3 analysis_output/phase3/phase3_run.py --strict > analysis_output/phase3/strict_baseline_console.txt 2>&1
python3 analysis_output/phase3/phase3_run.py --device > analysis_output/phase3/default_device_console.txt 2>&1
python3 analysis_output/phase3/phase3_run.py --strict --device > analysis_output/phase3/strict_device_console.txt 2>&1
python3 analysis_output/phase3/postprocess.py
sha256sum dump202611220912.abs
```

`phase3_run.py` defaults to 100 million fast-mode estimated instructions with 5-million sampling intervals. The startup variant first stops at entry and runs 100,000 callbacks under the simulator's full hook; its output is moved by `postprocess.py` from `strict_startup_instructions.csv` to `maincode_startup_trace.csv`. Re-running the script overwrites this phase's outputs but never changes previous reports. `postprocess.py` compares startup traces, emits the combined decoder and device tables, independently decompresses three file streams and computes hashes.

- `PHASE3_REPORT.md`: evidence and limitations.
- `maincode_startup_trace.csv`, `default_startup_instructions.csv`: strict/default 100k callback windows.
- `maincode_function_transitions.csv`: selected strict control-flow instructions, not function names.
- `lzma_operations.csv`, `*_result.json`, `independent_streams.json`: decoder registers, matching input/output and sampled screens.
- `device_register_trace.csv`: both bounded device observer traces; `display_initialization_trace.csv` is a filtered subset. A PC from fast mode is a block start; not necessarily the instruction. At most 3,000 reads and writes combined per group per run. The observer is after read handlers and before write handlers. Source `src/simulator.py:1999-2075` documents this.
- `first_frame_evidence.md`, PNGs: periodic screenshots, not the exact first frame.
- `*_console.txt`, `*_log.txt`, `*_uart.txt`: raw captured output. `attempt1/`, `attempt2/`: exploratory failed traces. `trace_phase3.py` is the exploratory instrument as modified for attempt 2, not an exact copy of attempt 1.

**Important:** Full-hook startup mode changes simulator time accounting and disables decoder/delay HLE while active. Separately, the C3503 model sets an OTP product and enforces GMA enable in source; this is not a physical validation. No hardware was accessed.
