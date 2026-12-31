#!/usr/bin/env python3
"""Run the ARM build of the halation or grain code, with its assembly, in an
emulator.

xpan_halation_arm_test.py TEST.elf NAME   (built by xpan_host_tests.sh)
Needs the Python package "unicorn"; says so and passes when it is missing.
"""
import subprocess, sys
try:
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_ARM
    from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_R0, UC_ARM_REG_PC
except ImportError:
    print("skipped: ARM", sys.argv[2], "test (pip install unicorn)")
    sys.exit(0)
elf = open(sys.argv[1], "rb").read()
word = lambda a, n=4: int.from_bytes(elf[a:a + n], "little")
uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
uc.mem_map(0, 32 << 20)
ph = word(28)
for i in range(word(44, 2)):
    p = ph + i * word(42, 2)
    if word(p) == 1:
        uc.mem_write(word(p + 8), elf[word(p + 4):word(p + 4) + word(p + 16)])
sym = {l.split()[2]: int(l.split()[0], 16) for l in subprocess.check_output(
    ["arm-none-eabi-nm", "--defined-only", sys.argv[1]], text=True).splitlines()}
end = 0x100
uc.reg_write(UC_ARM_REG_SP, (32 << 20) - 64)
uc.reg_write(UC_ARM_REG_LR, end)
uc.emu_start(sym["arm_main"], end)
bad = uc.reg_read(UC_ARM_REG_R0)
if uc.reg_read(UC_ARM_REG_PC) != end or bad:
    print("FAIL: ARM", sys.argv[2], "code, result", bad)
    sys.exit(1)
print("ok: the camera's build of the", sys.argv[2], "code gives the same result")
