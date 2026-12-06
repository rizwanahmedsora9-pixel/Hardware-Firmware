# Known unknowns — final stopping point

- Exact guest caller instructions and true runtime compressed bytes consumed for all old SDK hook calls; successful native decoder execution; later guest read/write consumption of buffers 2 and 3.
- Exact section identities/BSS, complete relocation, all post-zero initialization, task/OSAL function identities, task control blocks, task registration, scheduler startup and first application task.
- Dynamic framebuffer allocations, complete display register/GE history, first actual write/frame, writer/caller/task, OSD drawing/text/font routines and overlay data provenance. CPU hook observed no writes to the single later sampled bitmap, not proof no write occurred.
- Exact cause of different CRC-run final PCs/timing, full CRC branch path and complete device behavior. Report 4's reconstructed stores are not independent memory-write observations.
- Physical C3503 silicon, receiver board compatibility, flash write protocol/partitions and the identity of the image the user separately reported testing. No physical tests or writes by this investigation.
