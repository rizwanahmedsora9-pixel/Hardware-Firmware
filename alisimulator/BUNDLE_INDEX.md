# Cleaned AliSimulator source project

This is the cleaned source project retained in the workspace. A separate downloadable source ZIP can be exported when requested; firmware images remain excluded from both the folder and any export.

## Included in this project folder

- Emulator source and native C++ core/build scripts (`src/`, `cpp/`).
- Python tests and their expected screenshot fixtures (`tests/`).
- Optional host-routed RNDIS USB networking and focused tests (`src/host_network.py`, `src/virtual_network.py`, `src/usb_network_ui.py`, `tests/test_virtual_network.py`); it is Ethernet/RNDIS, not RT/MT chipset emulation.
- Documentation, notes, configuration, dependency list, and launch scripts.
- Documentation illustrations and test baselines are retained; live-run evidence and captures are not.

## Removed

All firmware images and matching sidecars, live evidence/capture outputs, run-result logs/reports, video samples, generated caches, and ZIP bundles. `dumps/` contains only a README noting that firmware data was removed. Firmware-dependent examples need an image and compatible profile supplied by the user.
