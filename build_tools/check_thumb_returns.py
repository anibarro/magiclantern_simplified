#!/usr/bin/env python3
"""Can a Thumb module (lvgl_ui) call this ARM core safely?

check_thumb_returns.py CORE.elf MODULE.mo...

On ARMv5 (Digic 4 / 5) "mov pc, lr" doesn't switch back to Thumb: a Thumb
caller goes on in ARM state and the camera crashes.  gcc never returns that
way for armv5te, but some libc assembly does, and a C function that ends in a
tail call to it returns the same way, e.g. a menu entry's update function
ending in strcpy().

Fails if a function reached by a tail call returns like that, or one that a
module imports.
"""
import collections, re, subprocess, sys

OBJDUMP, NM = "arm-none-eabi-objdump", "arm-none-eabi-nm"
TAIL = re.compile(r"b(eq|ne|cs|cc|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)?$")


def old_returns(elf):
    """functions with the old return -> and those that tail call them"""
    old, callers, func, count = set(), collections.defaultdict(set), None, 0
    dis = subprocess.check_output([OBJDUMP, "-d", "--no-show-raw-insn", elf], text=True)
    for line in dis.splitlines():
        m = re.match(r"[0-9a-f]+ <(.+)>:", line)
        if m:
            func = m[1]
            count += 1
            continue
        m = re.match(r"\s*[0-9a-f]+:\t(\S+)\s*(.*)", line)
        if not m or func is None:
            continue
        op, args = m.groups()
        if op.startswith("mov") and args.startswith("pc, lr"):
            old.add(func)
        elif TAIL.match(op):
            target = re.search(r"<([^>+]+)>", args)
            if target and target[1] != func:
                callers[target[1]].add(func)
    if not count:
        sys.exit("FAIL: no code found in " + elf)
    reach, todo = set(old), list(old)
    while todo:
        for caller in callers[todo.pop()] - reach:
            reach.add(caller)
            todo.append(caller)
    return old, reach


def main():
    old, reach = old_returns(sys.argv[1])
    bad = sorted(reach - old)
    for module in sys.argv[2:]:
        out = subprocess.check_output([NM, "-u", module], text=True)
        bad += ["%s (used by %s)" % (s, module) for s in sorted(old & set(out.split()))]
    if bad:
        print("FAIL: these return with \"mov pc, lr\" (from %s), a Thumb module crashes:"
              % ", ".join(sorted(old)))
        print("  " + "\n  ".join(bad))
        sys.exit(1)
    print("ok: Thumb modules can call the core (old returns only in: %s)"
          % (", ".join(sorted(old)) or "none"))


main()
