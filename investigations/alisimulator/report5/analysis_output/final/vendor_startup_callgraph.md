# Bounded post-zero call relationships

**VERIFIED:** Strict full-hook callbacks (not uninstrumented fast boot) contain the following control-transfer sites; the table records raw opcodes, registers and candidate post-delay callback. Names, exact function sizes and all callers are **UNKNOWN**.

```text
0x800012f0 jalr $v0 -> next post-delay callback 0x801c26dc
  0x801c26e8 jal 0x801849f4
    0x801849fc jal 0x800032a0 -> jr $ra 0x80003418
    0x80184a08 jal 0x800040b8 -> 0x800032a0 -> return
  0x801c2704 jal 0x801849b0
  0x801c270c jal 0x801c25dc -> 0x801c2590
  0x801c2714 jal 0x801a4e40
  0x801c271c jal 0x801c2168 -> 0x80339c5c -> further calls
    ... 0x80339a14 jal 0x80338324
        0x80338384 jal 0x80338098 -> repeated zero-valued stores
```

This is a subset of dynamically recorded callback order, not a complete control-flow graph; delay-slot and full-hook effects must be retained. The 20,000 callback limit ends in the last loop; no scheduler or task entry was identified. See `post_zero_disassembly.csv` and `vendor_function_map.csv` for exact evidence and earlier first 100,000 callbacks in Report 3.
