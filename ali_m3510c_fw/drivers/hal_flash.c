#include "drivers/hal_flash.h"
#include "drivers/hal_ali3510c.h"
#include "os/osal.h"

/* --- SPI controller (project spec offsets; see the header's TRUTH LEVEL note) */
#define SPI_CTRL_BASE       (ALI_SOC_BASE + 0x98UL)
#define SPI_REG_CFG         (SPI_CTRL_BASE + 0x00UL)
#define SPI_REG_ADDR        (SPI_CTRL_BASE + 0x04UL)
#define SPI_REG_DATA        (SPI_CTRL_BASE + 0x08UL)
#define SPI_REG_STATUS      (SPI_CTRL_BASE + 0x0CUL)
#define SPI_CFG_CS_LOW      (1u << 0)
#define SPI_STAT_BUSY       (1u << 0)
#define SPI_STAT_WIP        (1u << 1)

/* SPI NOR opcodes (JEDEC, part-independent). */
#define CMD_WREN            0x06u
#define CMD_RDSR            0x05u
#define CMD_READ            0x03u
#define CMD_PP              0x02u
#define CMD_SE_4K           0x20u
#define CMD_RDID            0x9Fu

#define SPI_TIMEOUT_LOOPS   2000000u

static int s_ready;

/* Subtraction avoids unsigned wraparound before any pointer or MMIO access. */
static int flash_range_valid(uint32_t off, uint32_t len)
{
    return off <= FLASH_TOTAL_SIZE && len <= FLASH_TOTAL_SIZE - off;
}

#if defined(__mips__)
#define FLASH_PTR(off)   ((const void *)(uintptr_t)(FLASH_MMAP_BASE + (uint32_t)(off)))
#else
/* Hosted builds: a real 4 MiB RAM image with the same semantics (erase sets 0xFF,
 * program may only clear bits). This is what lets db_save()/db_init() be unit
 * tested on a PC instead of only on a bench. */
static uint8_t s_host_flash[FLASH_TOTAL_SIZE];
#define FLASH_PTR(off)   ((const void *)&s_host_flash[(uint32_t)(off)])
#endif

static int spi_wait_idle(void)
{
    for (uint32_t i = 0; i < SPI_TIMEOUT_LOOPS; i++)
        if (!(REG32(SPI_REG_STATUS) & SPI_STAT_BUSY)) return 0;
    return -1;
}

static int spi_wait_wip_clear(void)
{
    /* Real SPI NOR needs RDSR polling; a wrong controller mapping fails here,
     * which is exactly what we want: erase returns an error, not a brick. */
    for (uint32_t i = 0; i < SPI_TIMEOUT_LOOPS; i++) {
        REG32(SPI_REG_ADDR) = CMD_RDSR;
        REG32(SPI_REG_CFG) = SPI_CFG_CS_LOW;
        if (spi_wait_idle()) return -1;
        if (!(REG32(SPI_REG_DATA) & 0x01u)) return 0;
    }
    return -1;
}

static int spi_cmd_addr(uint8_t cmd, uint32_t addr)
{
    if (spi_wait_idle()) return -1;
    REG32(SPI_REG_ADDR) = ((uint32_t)cmd << 24) | (addr & 0x00FFFFFFu);
    REG32(SPI_REG_CFG) = SPI_CFG_CS_LOW;
    return spi_wait_idle();
}

int flash_init(void)
{
    s_ready = 0;
#if !defined(__mips__)
    memset(s_host_flash, 0xFF, sizeof s_host_flash);
    hal_printf("[flash] host RAM backend (%u KiB emulated)\n",
               (unsigned)(FLASH_TOTAL_SIZE / 1024u));
    s_ready = 1;
    return 0;
#else
    uint32_t jedec = 0;
    if (spi_cmd_addr(CMD_RDID, 0) == 0) jedec = REG32(SPI_REG_DATA);
    REG32(SPI_REG_CFG) = 0;
    /* Winbond/GigaDevice/Macronix 32 Mbit parts all answer 0xEF/0xC8/0xC2 in the
     * top byte; a zero or 0xFF means the mapping is wrong. */
    if (jedec == 0 || jedec == 0xFFFFFFFFu) {
        hal_printf("[flash] JEDEC read failed (0x%08X) — controller mapping unverified\n", jedec);
        return -1;
    }
    hal_printf("[flash] JEDEC 0x%08X, %u KiB\n", jedec, (unsigned)(FLASH_TOTAL_SIZE / 1024u));
    s_ready = 1;
    return 0;
#endif
}

int flash_selftest(void)
{
    /* A genuine dump starts with the ALi block header: "NCRC" at offset 12 and
     * "HEAD" at 0x258 — verified against a real unit image. */
    if (memcmp(FLASH_PTR(12), "NCRC", 4) != 0) return -1;
    if (memcmp(FLASH_PTR(0x258), "HEAD", 4) != 0) return -2;
    return 0;
}

int flash_read(uint32_t off, void *dst, uint32_t len)
{
    if (!flash_range_valid(off, len)) return -1;
    if (!len) return 0;
    memcpy(dst, FLASH_PTR(off), len);
    return 0;
}

const uint8_t *flash_map_ptr(uint32_t off)
{
    if (off >= FLASH_TOTAL_SIZE) return 0;
    return (const uint8_t *)FLASH_PTR(off);
}

int flash_erase_sector(uint32_t off)
{
    if (!s_ready) return -1;
    if (off % FLASH_SECTOR_SIZE) return -2;
    if (off >= FLASH_TOTAL_SIZE) return -2;
#if !defined(__mips__)
    memset(&s_host_flash[off], 0xFF, FLASH_SECTOR_SIZE);
    return 0;
#endif
    if (spi_cmd_addr(CMD_WREN, 0)) return -3;
    if (spi_cmd_addr(CMD_SE_4K, off)) return -4;
    return spi_wait_wip_clear();
}

int flash_erase_range(uint32_t off, uint32_t len)
{
    if (!s_ready || !flash_range_valid(off, len) ||
        ((off | len) & (FLASH_SECTOR_SIZE - 1u))) return -1;
    for (uint32_t a = off; a < off + len; a += FLASH_SECTOR_SIZE)
        if (flash_erase_sector(a)) return -1;
    return 0;
}

int flash_program(uint32_t off, const void *src, uint32_t len)
{
    const uint8_t *p = (const uint8_t *)src;
    if (!s_ready) return -1;
    if (!flash_range_valid(off, len)) return -2;
    if ((off | len) & (FLASH_PAGE_SIZE - 1u)) {
        /* Page-crossing writes are the classic way to corrupt a database bank;
         * refuse them instead of silently splitting. */
        return -2;
    }
#if !defined(__mips__)
    while (len) {
        for (uint32_t i = 0; i < FLASH_PAGE_SIZE; i++)
            if (s_host_flash[off + i] != 0xFF) return -6;   /* not erased */
        memcpy(&s_host_flash[off], p, FLASH_PAGE_SIZE);
        off += FLASH_PAGE_SIZE; p += FLASH_PAGE_SIZE; len -= FLASH_PAGE_SIZE;
    }
    return 0;
#else
    while (len) {
        if (spi_cmd_addr(CMD_WREN, 0)) return -3;
        if (spi_cmd_addr(CMD_PP, off)) return -4;
        for (uint32_t i = 0; i < FLASH_PAGE_SIZE; i += 4) {
            const uint8_t *q = p + i;
            REG32(SPI_REG_DATA) = (uint32_t)q[0] | ((uint32_t)q[1] << 8) |
                                  ((uint32_t)q[2] << 16) | ((uint32_t)q[3] << 24);
        }
        if (spi_wait_wip_clear()) return -5;
        off += FLASH_PAGE_SIZE; p += FLASH_PAGE_SIZE; len -= FLASH_PAGE_SIZE;
    }
    return 0;
#endif
}

int flash_verify(uint32_t off, const void *src, uint32_t len)
{
    if (!flash_range_valid(off, len)) return -1;
    if (!len) return 0;
    return memcmp(FLASH_PTR(off), src, len) ? -1 : 0;
}

uint32_t flash_crc32(uint32_t off, uint32_t len)
{
    if (!flash_range_valid(off, len) || !len) return 0;
    return crc32_ieee(FLASH_PTR(off), len, 0);
}
