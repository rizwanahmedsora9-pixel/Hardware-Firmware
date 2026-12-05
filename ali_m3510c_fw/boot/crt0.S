/* ALi M3510C entry point.
 * Do not rely on inherited interrupt, stack, or global-pointer state. The
 * emulator trace observes vendor execution at 0x80000200 after decompression;
 * it does not establish the handover contract on physical hardware. RAM must
 * already be accessible. Nothing uses a stack before the code sets one. */
    .set    noreorder
    .set    noat
    .section .text.start, "ax"
    .globl  _start
    .ent    _start
_start:
    /* Clear the CP0 Status register: no interrupts, kernel mode, no FPU. */
    mtc0    $zero, $12
    ehb

    /* Stack. Grows down from _stack_top (0x81BFFFF0). */
    lui     $sp, %hi(_stack_top)
    addiu   $sp, $sp, %lo(_stack_top)
    /* Keep one dead word so a corrupted frame traps instead of wrapping. */
    addiu   $sp, $sp, -16

    /* Zero the .bss. The loader does not guarantee zeroed DRAM. */
    lui     $t0, %hi(_bss_start)
    addiu   $t0, $t0, %lo(_bss_start)
    lui     $t1, %hi(_bss_end)
    addiu   $t1, $t1, %lo(_bss_end)
1:  beq     $t0, $t1, 2f
    nop
    sw      $zero, 0($t0)
    b       1b
    addiu   $t0, $t0, 4
2:
    /* With -G 0 and -mno-abicalls, $gp is not used for addressing, but the ABI
     * still wants it pointing into the small-data window. */
    .set    at
    la      $gp, _gp
    .set    noat

    jal     main
    nop

    /* main() must not return. If it does, park the core. */
3:  b       3b
    nop
    .end    _start
    .size   _start, . - _start
