#include "drivers/hal_flash.h"
#include <stdint.h>
#include <stdio.h>

#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(void)
{
    uint8_t page[FLASH_PAGE_SIZE] = {0}, result[FLASH_PAGE_SIZE];
    CHECK(flash_init() == 0);
    CHECK(flash_program(FLASH_TOTAL_SIZE - FLASH_PAGE_SIZE, page, sizeof page) == 0);
    CHECK(flash_read(FLASH_TOTAL_SIZE - FLASH_PAGE_SIZE, result, sizeof result) == 0);
    CHECK(flash_verify(FLASH_TOTAL_SIZE - FLASH_PAGE_SIZE, page, sizeof page) == 0);
    CHECK(flash_program(FLASH_TOTAL_SIZE, page, sizeof page) != 0);
    CHECK(flash_program(UINT32_MAX - 255u, page, sizeof page) != 0);
    CHECK(flash_read(UINT32_MAX, result, 2) != 0);
    CHECK(flash_verify(UINT32_MAX, page, 2) != 0);
    CHECK(flash_crc32(UINT32_MAX, 2) == 0);
    CHECK(flash_read(FLASH_TOTAL_SIZE, result, 0) == 0);
    CHECK(flash_verify(FLASH_TOTAL_SIZE, page, 0) == 0);
    CHECK(flash_erase_range(FLASH_TOTAL_SIZE - FLASH_SECTOR_SIZE, FLASH_SECTOR_SIZE * 2) != 0);
    CHECK(flash_verify(FLASH_TOTAL_SIZE - FLASH_PAGE_SIZE, page, sizeof page) == 0);
    CHECK(flash_erase_range(UINT32_MAX - 4095u, FLASH_SECTOR_SIZE) != 0);
    CHECK(flash_erase_range(0, 1) != 0);
    CHECK(flash_erase_range(FLASH_TOTAL_SIZE - FLASH_SECTOR_SIZE, FLASH_SECTOR_SIZE) == 0);
    CHECK(flash_read(FLASH_TOTAL_SIZE - FLASH_PAGE_SIZE, result, sizeof result) == 0);
    for (unsigned i = 0; i < sizeof result; ++i) CHECK(result[i] == 0xff);
    puts("PASS: flash bounds and no partial erase on invalid range");
    return 0;
}
