# Reproduction

From repository root, Linux; commands actually run, subject to environment paths and simulator timing. Do not run against hardware.

```sh
mkdir -p /tmp/ali-investigation
unzip -q -o AliSimulator_Repacked_Remote_App_Source.zip -d /tmp/ali-investigation
python3 -m pip install --target /tmp/ali-investigation/deps unicorn==2.1.4 capstone==5.0.9 numpy==2.4.6 pillow==13.0.0
python3 -m pip install --target /tmp/ali-investigation/toolchain ziglang==0.15.2
export ZIG=/tmp/ali-investigation/toolchain/ziglang/zig
export ALISIM_SRC=/tmp/ali-investigation/AliSimulator_Repacked_Remote_App/src
export PYTHONPATH=/tmp/ali-investigation/deps
export BUILD_DATE=2026-12-05
make -C ali_m3510c_fw full
make -C ali_m3510c_fw linker-check
make -C ali_m3510c_fw BUILD=build/asan HOST_C='-std=c99 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -I. -Ios -Idrivers -Iapp -Inet' build/asan/test_flash_bounds
ASAN_OPTIONS=detect_leaks=0 ali_m3510c_fw/build/asan/test_flash_bounds
export PYTHONPATH="$ALISIM_SRC:/tmp/ali-investigation/deps"
python3 analysis_output/phase4/zero_fill_probe.py --strict
python3 analysis_output/phase4/zero_fill_probe.py
python3 analysis_output/phase4/make_tables.py
```

The full pipeline generates experimental artifacts under ignored `ali_m3510c_fw/build/`. The simulator reports include absolute paths from this machine; they are evidence, not portable paths. Zero-fill script produces pre-instruction callback aggregates, not bus write events; table is reconstructed from checked invariant. Report 3's baseline is separate and was not rerun here. Different timing may affect simulator results. The source ZIP, dependencies and toolchain are required to reproduce; no firmware images are executed on the host CPU. Avoid flashing generated artifacts.
