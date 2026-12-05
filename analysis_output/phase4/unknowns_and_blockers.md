# Unknowns and next tests

- **UNKNOWN:** first guest read/write of each decompressed buffer, native LZMA execution, caller instructions for each HLE call and actual runtime compressed bytes consumed. Use tightly scoped post-decode read/write instrumentation and compare an untouched baseline, including model-side writes.
- **UNKNOWN:** full memory initialization beyond the first 100 callbacks after zero-fill; relocation and exact data/BSS boundaries need additional trace and static evidence.
- **UNKNOWN:** OSAL, scheduler, tasks, TCBs and OSD functions. Runtime call-site and argument evidence plus independent static matching are required; do not assign names by resemblance.
- **UNKNOWN:** first framebuffer write/change. Watch the dynamic GMA head and its actual bitmap aliases, and observe GE model writes as well as CPU writes. Prior general hooks failed with CP0 exceptions; targeted probes require validation against a baseline.
- **UNKNOWN:** physical hardware behavior, exact user-tested image, controller register mapping, flash erase/program and partition safety. A backed-up board, correct datasheet and safe reversible tests are required. No flashing was done.
- **UNKNOWN:** untested subsystems and edge cases; 7/7 pipeline and host sanitizer are bounded tests, not full firmware or hardware coverage.
