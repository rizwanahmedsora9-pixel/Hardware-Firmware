# Source reference index
All paths are inside `AliSimulator_Repacked_Remote_App_Source.zip` under its top-level directory; the zip has no simulator Git commit.

- `src/chips/base.py:74-130`: chain traversal and host maincode decode.
- `src/chips/__init__.py`: detection order and family classes.
- `src/chips/c3503.py:63-130,210-218`: matching, image flags, chip variant, startup stack.
- `src/chips/c3505.py:30,77-92`: inheritance, RAM configuration, NCRC patch, inherited startup.
- `src/chips/m3821.py:59-62,517-580,597-611`: SRAM constants, mapping and boot ROM startup.
- `src/simulator.py:103-155,479-569,1441-1550,1590-1596,5550-5963,6704-6760`: engine, mapping, loading, decoder and run loop.
- `src/tv_gui.py:413-444`: GUI load and restart (not the route used).
- `src/simulator_cpp.py`: separate C++ backend, not selected.
- `src/gma_capture.py`, `src/video_m36.py`, `src/ge_m36f.py`: graphics-related source; runtime behavior not examined here.
