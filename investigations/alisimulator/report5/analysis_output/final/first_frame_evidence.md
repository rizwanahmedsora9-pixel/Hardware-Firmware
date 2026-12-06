# First sampled display evidence

**VERIFIED:** `*_baseline_result.json` and `*_device_result.json` record captures at 0 and every 5 million simulator-estimated instructions through 100 million. Device-observer runs first show 178,736 nonblack pixels at 90 million in both CRC modes. Baselines first show that count at 85 million default and 95 million strict. These estimates and timing differ by run; the default baseline is black again at 100 million. A blank sample before a later nonblank sample does not exclude unobserved earlier frames.

**VERIFIED:** `default_device_initial.png`, `strict_device_initial.png` are initial captures; `default_device_first_sampled_nonblank.png`, `strict_device_first_sampled_nonblank.png` are the first nonblank *sampled* frames. The 1280×720 RGB capture was produced by `sim.capture_screen`; nonblack means at least one nonzero RGB component, not a physical video signal.

**VERIFIED:** Strict device JSON contains the current GMA head words at that sample. `src/gma_capture.py:1-20` describes its `+0x10` bitmap dimensions (1280×720), `+0x14` pitch (2560), `+0x1c` bitmap physical address `0x018dea80`, and format field 5 (ARGB1555 in that model). This is not a measured physical frame buffer. See `display_initialization_trace.csv` for selected guest register writes and `PHASE3_REPORT.md` for simulator policy that forces the enable bit.

**UNKNOWN:** exact first visible frame, first pixel write, first display-producing instruction, complete DMA/list sequence and overlay drawing function. No claim of first-frame timing is made.

**VERIFIED, final probe:** The strict CPU-watchpoint run's first sampled nonblack image is at 90M estimated instructions; see `strict_baseline_first_sampled_nonblank.png` and `strict_baseline_result.json`. It is not the first output or a memory-write watchpoint event. The previous strict uninstrumented baseline first sampled nonblack at 95M, illustrating timing sensitivity.
