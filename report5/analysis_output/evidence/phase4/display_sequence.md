# Display sequence

**VERIFIED:** Phase 3 observed selected GMA writes including `0xb8006300` and `0xb8006304`, followed by sampled nonblank captures, not necessarily the first frame. The existing emulator forces GMA enable; register observer PCs in fast mode are translation-block starts. See Phase 3 `display_initialization_trace.csv`, report and screenshots. Phase 4 custom firmware captures are a different payload.

**UNKNOWN:** exact first pixel/background write, drawing function, object, caller, task, and whether a CPU write or modeled graphics operation produced it. No framebuffer write or GMA/DMA list trace was collected in the Phase 4 run.
