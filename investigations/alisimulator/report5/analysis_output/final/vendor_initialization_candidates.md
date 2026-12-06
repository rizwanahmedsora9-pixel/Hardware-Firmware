# Vendor initialization candidates

**VERIFIED:** Phase 4 callback trace reaches post-zero `0x80001240`, with A0 `0x80d4b278`, A1 `0x80d4b270`. Disassembly at `0x80001240–0x80001274` sets SP and GP, and attempts an `sw` of `0xabcdef12` at `0x8000126c`. CP0 and device instructions follow (`post_zero_disassembly.csv`). The computed stack base from instructions is `0x80addbb0` and aligned SP `0x80ae1bb0`; GP becomes `0x809587a8` (arithmetic from observed LUI/addiu/AND sequences). This is not a measured stack size or memory-ownership proof.

**VERIFIED:** The newly bounded strict trace records 20,000 pre-instruction callbacks after loop exit and 41 distinct `jal`, `jalr`, and `jr` sites (see `vendor_function_map.csv`). At callback 1261 a `jal` to `0x80338098` is followed by four `sw $a1` instructions per pass, A1 zero and A0 initially `0x80d4c000`; the window ends while that loop is still active. A2 controls a count-down but its complete initial value was not captured by this probe. This supports a second zero-store loop, not its full range or purpose. No independent write-watchpoint or completed loop is established.

**UNKNOWN:** ELF BSS/relocation boundaries, task identities, complete initialized-data copying, task creation and scheduler. Task-related string literals in the maincode host decode provide static leads, not proof that a specific observed routine creates a task.
