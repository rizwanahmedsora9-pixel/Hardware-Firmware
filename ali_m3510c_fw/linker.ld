/* ALi M3510C — flat, no-MMU image.
 * KSEG0 cached RAM at 0x80000000, DMA window at 0x81C00000 (uncached alias used
 * by the drivers through DMA_ADDR()). The supplied dump's AliSimulator run
 * observed decompression and execution at 0x80000200; physical behavior is
 * not established by that result. */
ENTRY(_start)

MEMORY
{
    RAM_KSEG0 (rwx) : ORIGIN = 0x80000200, LENGTH = 28M - 0x200
    RAM_DMA   (rw)  : ORIGIN = 0x81C00000, LENGTH = 4M
}

_stack_top = 0x81BFFFF0;
/* Engineering reserve for this firmware, not a measured maximum stack usage.
 * Keep static allocations below it; runtime stack overflow still needs checking. */
_stack_reserve = 64K;
_stack_limit = _stack_top - _stack_reserve;
_gp        = _data_start + 0x7ff0;   /* ABI small-data window; unused with -G 0 */

SECTIONS
{
    .text : ALIGN(16)
    {
        *(.text.start)
        *(.text .text.*)
    } > RAM_KSEG0

    .rodata : ALIGN(16)
    {
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
    } > RAM_KSEG0

    .data : ALIGN(16)
    {
        _data_start = .;
        *(.data .data.*)
        *(.sdata .sdata.*)
        _data_end = .;
    } > RAM_KSEG0

    .bss (NOLOAD) : ALIGN(16)
    {
        _bss_start = .;
        *(.bss .bss.*) *(COMMON) *(.sbss .sbss.*)
        . = ALIGN(16);
        _bss_end = .;
    } > RAM_KSEG0

    .dma_buffers (NOLOAD) : ALIGN(32)
    {
        _dma_start = .;
        /* The OSD framebuffer comes first and the section starts at the very
         * beginning of RAM_DMA, so it lands exactly on 0x81C00000 — the address
         * the video back-end reads. osd_init() prints a warning if it does not,
         * because a silent mismatch looks like a scrambled picture, not a bug. */
        *(.dma_buffers.osd)
        *(.dma_buffers)
        *(.dma_buffers.*)
        . = ALIGN(32);
        _dma_end = .;
    } > RAM_DMA

    /* The simulator observed decompression to 0x80000200 and execution there;
     * these assertions guard our image layout, not physical receiver behavior. */
    ASSERT(_start == ORIGIN(RAM_KSEG0), "_start must be at the maincode load address")
    ASSERT(_bss_end <= _stack_limit, "static RAM overlaps reserved stack")
    ASSERT(_dma_start == ORIGIN(RAM_DMA), "DMA section moved from its configured base")
    ASSERT(_dma_end <= ORIGIN(RAM_DMA) + LENGTH(RAM_DMA), "DMA section exceeds its window")

    /* Nothing the core cannot execute or the loader cannot use belongs in the
     * image: unwind tables are pointless without an unwinder, and the ABI flags
     * section only means something to an ELF loader this board does not have. */
    /DISCARD/ : {
        *(.comment)
        *(.note*)
        *(.MIPS.abiflags)
        *(.reginfo)
        *(.pdr)
        *(.eh_frame*)
        *(.gnu.*)
        *(.llvm_addrsig)
        /* With -fno-pic and -mno-abicalls nothing may reference a GOT; if some
         * translation unit ever does, discarding it turns a silent stale pointer
         * at 0x80000000 into a link error. */
        *(.got) *(.got.plt)
        *(.debug*)
        *(.data.rel.ro*)
    }
}
