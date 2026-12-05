# AliSimulator-tested firmware image

`firmware.abs` is a 4 MiB NCRC image repacked from the supplied ALi dump. It
boots through the dump's native boot path in AliSimulator as C3503 variant
`0xC000`; MENU opens the custom Main Menu in the simulator's GMA capture.

SHA-256: `d49a0ee929c7ce2c04f81fbfd5fb91625b85cba2cc07c85a10e689547efc8514`

This verifies behavior in AliSimulator only. The display register mapping and
physical receiver compatibility have not been verified on hardware. Do not
flash this image to a receiver based on the simulator result alone.
