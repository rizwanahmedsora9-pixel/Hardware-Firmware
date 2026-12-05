# Which file is which, and why a loader rejects the raw one

Written after someone tried the released 154 KB `ali_m3510c_fw.bin` in a loader
and it was refused. The build was fine; the **container** was wrong. This note
exists so the next person does not have to rediscover that.

## The three artefacts

| File | Size | Shape | Consumed by |
|---|---|---|---|
| `ali_m3510c_fw.bin` | 154,446 | raw maincode, first word is the entry instruction, **no header** | `sim/run.mjs`, `sim/ui.html`, `tools/alisim_boot.py` (loads at `0x80000200`), any flash programmer pointed at `0x020000` |
| `FIRMWARE.BIN` | 154,482 | same payload behind a 36-byte `ALIFW01` header | the firmware's own USB/OTA upgrade path in `app/usb_ota_upgrade.c` |
| `ali_m3510c_fw_full_4mb.bin` | 4,194,304 | whole-chip image, payload at `0x020000`, bootloader region `0xFF` | serial loader only |

Nothing here is an official ALi `.abs`/NCRC container. A stock receiver checks a
vendor header before it will touch flash, so it rejects all three — that is the
expected answer, not a fault. See `BRINGUP.md` §3 for the container question and
the unreconciled partition map.

## The ALIFW01 header

36 bytes, little-endian, must match `ota_header_t` in `app/usb_ota_upgrade.h`:

```
  0  char     magic[8]      "ALIFW01\0"
  8  uint32_t version       1
 12  uint32_t payload_len   154446
 16  uint32_t payload_crc   zlib/IEEE CRC32 of the payload, 0x2CC8E691
 20  uint32_t build_date    YYYYMMDD, taken from FW_BUILD_DATE in the image
 24  uint32_t header_crc    CRC32 of bytes 0..23
 28  uint8_t  reserved[8]
```

`tools/pack_fw.py` writes it; `ota_check()` recomputes both CRCs. Since the
build date is recovered from the image itself, rebuilding gives a byte-identical
file rather than one that changes with the day you pack it.

## Proof, not assertion

`make ota-check` runs the firmware's own validator against the shipped files:

```
$ make ota-check
ota_check(dist/FIRMWARE.BIN) = 0  ACCEPTED
ota_check(dist/ali_m3510c_fw.bin) = -4  REJECTED (must be rejected)
ota_apply(dist/FIRMWARE.BIN) = 0
[ota] maincode written: 154446 bytes at 0x020000
readback at 0x020000: identical
bootloader 0x0..0x1FFFF: still erased, not written
PASS: 0 failure(s)
```

The other host tests build a container in RAM and validate it, which only shows
the code agrees with itself. `tests/host_test_ota_file.c` reads a file from disk
instead, so the two formats stay distinguishable.

## If you are trying to update a real receiver

Do not. There is no published vendor image and the partition map is unreconciled
(`BRINGUP.md` §3). In particular, the supplied real dump is an NCRC chunked image,
while `pack_fw.py` emits a flat payload at `0x020000`; the packer now refuses that
mismatch. No supported live-receiver flashing path is established. Keep the
original dump for recovery and do not write any generated image until the exact
vendor loader/container and partition map have been reconciled.
