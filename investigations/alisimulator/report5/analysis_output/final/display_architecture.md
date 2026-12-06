# Display architecture

**VERIFIED:** The simulator models GMA heads, linked regions and format/pitch/bitmap fields (`source_refs/gma_capture.py:1-20,643+`). It intercepts GE commands at `0xb800a004`, executes IO or command lists into RAM and signals modeled GE completion (`source_refs/simulator.py:2350-2394`, `ge_m36f.py:118-160`). C3503 forces layer 0 enable (`source_refs/chips/c3503.py:150-167`). Phase 3 logs bounded guest MMIO writes; dynamic head lifecycle, actual first output and full DMA/GE sequence were not captured.

**UNKNOWN:** guest font/text/rectangle functions, OSD object creation, channel-info source and exact first pixel. The watchpoint result and later screenshot are described in `framebuffer_mapping.md` and `first_frame_evidence.md`, not misrepresented as first-write proof. A native helper may execute graphics operations on the host; PC in a CPU memory callback cannot describe all model-side writes.
