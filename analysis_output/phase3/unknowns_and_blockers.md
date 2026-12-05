# Unknowns and blockers

- **UNKNOWN:** guest instruction call sites, decoded output 2 and 3 consumption, and runtime decoder bytes consumed; only RA and independently matched stream lengths are known.
- **UNKNOWN:** complete relocation, true BSS extent/completion, task creation/scheduler/application functions, cache/interrupt semantics; 100,000 instructions stop inside the observed zero-fill loop.
- **UNKNOWN:** exact first display output, framebuffer's first nonzero store, full GMA/GE/DMA sequence and overlay drawing function. Screen sampling is periodic, not continuous.
- **UNKNOWN:** reads/writes outside the observer's selected ranges or after 3,000 events per group, exact instruction PC for fast-mode MMIO (reported PC is a block start), exceptions and transitions outside startup window.
- **UNKNOWN:** cause of CRC-run final-PC differences; observed variability does not isolate CRC.
- **VERIFIED:** exploratory raw-hook attempts failed with Unicorn CPU exceptions; attempts retained under `attempt1/` and `attempt2/`. Switching to simulator-supported full tracing after the entry breakpoint produced 100,000 callbacks in both modes. Full tracing changes simulator HLE and timing; do not interpret its later execution as identical to fast mode.
- **UNKNOWN:** physical silicon behavior, board mapping, and whether the user's separately reported real-board test used this exact dump. The emulator's injected OTP and forced GMA enable policy are not physical measurements.
