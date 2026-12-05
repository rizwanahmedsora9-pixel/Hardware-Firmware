/* SPI NOR flash: 4 MiB, memory-mapped reads, 4 KiB sectors, 256 B pages.
 *
 * TRUTH LEVEL: the partition layout and the 4 MiB geometry are verified from a
 * real H27 dump (NCRC block table, see docs/research/.../soc-and-memory-map.md).
 * The controller programming sequence below (WREN/SE/PP/RDSR) is the industry-
 * standard SPI NOR command set; the *register offsets* in the SoC window are the
 * project specification's, NOT measured — the disassembly shows 0xB8000098..0xA4
 * carrying strap data on this silicon, so read docs/BRINGUP.md §2 before
 * trusting a single erase. flash_selftest() is the guard. */
#ifndef HAL_FLASH_H
#define HAL_FLASH_H

#include <stdint.h>
#include <stddef.h>

#define FLASH_MMAP_BASE     0xAFC00000UL
#define FLASH_TOTAL_SIZE    0x00400000UL
#define FLASH_SECTOR_SIZE   0x00001000UL
#define FLASH_PAGE_SIZE     0x00000100UL
#define FLASH_SECTOR_COUNT  (FLASH_TOTAL_SIZE / FLASH_SECTOR_SIZE)

/* Flat-layout project map only. It does NOT match the supplied vendor chunk
 * chain (maincode header at 0x022000): see docs/BRINGUP.md. */
#define PART_BOOTLOADER     0x000000UL
#define PART_MAINCODE       0x020000UL
#define PART_MAINCODE_SIZE  0x00380000UL
#define PART_LOGO           0x3A0000UL
#define PART_LOGO_SIZE      0x00020000UL
#define PART_DEFAULTDB      0x3C0000UL
#define PART_DEFAULTDB_SIZE 0x00020000UL
#define PART_USERDB_A       0x3E0000UL
#define PART_USERDB_B       0x3F0000UL
#define PART_USERDB_SIZE    0x00010000UL

int      flash_init(void);
int      flash_selftest(void);          /* 0 = MMAP looks like a real dump */
int      flash_read(uint32_t off, void *dst, uint32_t len);
int      flash_erase_sector(uint32_t off);
/* Range erases require sector-aligned offset AND length; invalid ranges fail
 * before any sector is touched. Controller safety is still unverified. */
int      flash_erase_range(uint32_t off, uint32_t len);
int      flash_program(uint32_t off, const void *src, uint32_t len);
int      flash_verify(uint32_t off, const void *src, uint32_t len);
uint32_t flash_crc32(uint32_t off, uint32_t len);
const uint8_t *flash_map_ptr(uint32_t off);   /* zero-copy read, only in MMAP window */

#endif /* HAL_FLASH_H */
