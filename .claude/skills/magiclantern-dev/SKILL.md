---
name: magiclantern-dev
description: Rules, code style and workflow for changing the Magic Lantern (magiclantern_simplified) codebase - core src/, platform/ cam ports, modules/, build system. Use before writing or reviewing any ML code, commit message or PR, so changes follow the main maintainer's (reticulatedpines / stephen-e, "SJE") conventions and the one-codebase-many-cameras philosophy.
---

# Magic Lantern development rules

Derived from CONTRIBUTING.md, LLM_POLICY.md, doc/CODING_STYLE and the
commit history of the main maintainer (reticulatedpines, also committing
as stephen-e; signs code notes as "SJE").  When these disagree with
old code in the tree, follow these: much old code predates them.

## 1. Philosophy: one codebase, every camera

- One source tree builds ~30 cams across Digic 4 to Digic X, VxWorks
  and DryOS, ARMv5 and ARMv7.  A change for one cam must not break any
  other.  "make" in platform/ must build all default cams.
- Cam differences live in data, not in scattered code:
  - `platform/<CAM>.<FW>/features.h`: `FEATURE_*` (user visible
    capability) and `CONFIG_*` (how the port works) flags.
  - `platform/<CAM>.<FW>/internals.h`: hardware / firmware facts
    (`CONFIG_DIGIC_678X`, `CONFIG_LOW_MEM_CAM`, `CONFIG_MMU_REMAP`...).
  - `consts.h`: addresses, with a comment saying how each was found
    (e.g. "can find via time limit literals, 1799000 (29m59s)").
  - `stubs.S`: firmware function addresses.
  - `gui.h`: button event codes (`BGMT_*`).  Every cam's buttons
    differ; never hardcode a code, use the names, and use
    `module_translate_key()` / `MODULE_KEY_*` in modules.
- Gate on capability, not on model.  Prefer `#ifdef FEATURE_X` or
  `#ifdef CONFIG_X` over `#if defined(CONFIG_200D) || ...`.  If you
  must add a model list, it's a hint a new CONFIG_ flag is wanted;
  say so in a FIXME (SJE does: "this would be better as a real CONFIG
  style flag, not Digic generation based").
- Hide what doesn't work.  It is fine for a feature to exist only on
  cams where it works, as long as it is disabled / hidden elsewhere.
- Safe by default.  Risky or untested code is off by default (flag,
  Makefile variable, or `#if` guard), so someone who finds the repo
  can't break their cam.  Enable only after real testing.
- Memory is precious, especially on `CONFIG_LOW_MEM_CAM` (1100D).
  Account for every big static array; shrink tables under
  `#ifndef CONFIG_LOW_MEM_CAM` where needed, and say how much it saves.
- Never let our code trigger a DryOS assert.  Validate before calling
  firmware (e.g. don't pass NULL / invalid semaphores; new DryOS
  asserts where old DryOS returned errors).
- Modules (`modules/*`) are built once, for armv5te, and run on every
  cam.  No cam specific `#ifdef` in modules: query the core at runtime,
  and only use symbols the core exports (check `build/*.dep` against
  `platform/<CAM>/build/magiclantern.sym`).

## 2. C style

- 4 space indent, never tabs (except Makefile recipes).  LF endings.
  No trailing whitespace.  Aim for 80 columns; longer is tolerated when
  splitting hurts readability, but don't add new very long lines.
- Allman braces for functions and blocks:

  ```c
  static int is_prop_allowed(uint32_t property)
  {
      if (property == PROP_FOO)
      {
          ...
      }
      return 0;
  }
  ```

  A single-statement `if` without braces is fine and common:
  `if (gain.sem != NULL)\n    give_semaphore(gain.sem);`
- Names are `lower_case_with_underscores`; macros and constants
  `UPPER_CASE`.  Prefix with the subsystem (`menu_`, `bmp_`, `raw_vid_`).
  Rename terrible names when touching them ("CURRENT_VALUE ->
  MENU_CURRENT_VALUE: so it's a bad name, rather than a terrible name").
- `NULL` for pointers, never `0`.  Compare explicitly: `if (ptr != NULL)`.
- `static` for everything not used outside the file; don't export
  getters nobody needs.  Forward declare statics at the top if needed.
- Use fixed width types (`uint32_t`, `uintptr_t`) for anything touching
  hardware or firmware structs; check struct sizes with
  `SIZE_CHECK_STRUCT()` when layout matters.
- No `#if 0` junk and no commented-out dead code in new work; delete it
  (git has history).  Existing `//~` lines can be left alone.
- `goto out;` style single exit for cleanup is fine and used.
- Allocate with ML wrappers: `malloc` / `free`, `fio_malloc` for
  DMA / file IO buffers, `tmp_malloc` for short lived.  Never the raw
  Canon allocators (mem.h makes them errors on purpose).
- Builds use `-Werror` with `-Wall -Wextra -Wundef -Wdouble-promotion`
  and friends (FATAL_WARNINGS default).  New code must add no warnings,
  on gcc 12+ and for both ARMv5 and ARMv7 cams.  Third party code may
  get `-w` locally in its own Makefile rule rather than being patched.
- `snprintf` / `printf` are Canon's `vsnprintf` from ROM, not libc
  (src/stdio.c): no floats, no `%u`, and `%%` takes an argument,
  shifting every later one (existing code passes a dummy `0` for it;
  seen on EOS M in qemu).  Don't trust its return value to be within
  the buffer (libc returns the untruncated length): clamp before using
  it as an offset.

## 3. Comments

ML code cannot be self-documenting: it depends on undocumented camera
behaviour.  Explain *why*, and what you observed, generously:

- "Here we sleep for 50ms to give the mirror time to settle, without
  this the 99D errors with MechERR NG on UART".
- Say what you don't know.  Guesses are labelled as guesses
  ("Guessing, we did this to keep the definition opaque").
- Notes to future devs: `// SJE FIXME ...`, `// FIXME ...`.  Use your
  own initials for your notes, not SJE's.
- Function contracts in comments above the function: what it returns,
  who may call it, what the caller must not do (see raw_vidx
  `get_empty_event()`).
- Document thread / task context and locking (`REQUIRES(menu_sem)`,
  `EXCLUDES(menu_sem)` annotations exist in menu.c, use them).

## 4. Commits

- Subject: `<area>: <lowercase summary>`, short, no trailing period.
  Area is a cam (`200D:`, `5D4:`, `100D, 650D, 700D, M:`), a subsystem
  (`menu:`, `bmp:`, `FIO:`, `MMU:`, `patch:`, `build:`), or a module
  (`mlv_lite:`, `sd_clock:`).  Examples from history:
  - `semaphores: doc behaviour and avoid audio asserts`
  - `consts: fix unsafe bodge for all new cams`
  - `6D2: enable FEATURE_OVERRIDE_MOVIE_30_MIN_LIMIT`
- Body: explain *why*, and the evidence.  Mention what was tested and
  where (qemu, which physical cam), and what wasn't.  Reference
  earlier commits by hash when relevant.  Short bodies are fine for
  small changes ("New cams require this.  Old cams shouldn't mind.").
- One self-contained unit of work per commit.  Big features are built
  up in pieces.  Whitespace-only changes go in their own commit,
  labelled as such ("ptpcam, whitespace only: make saner").
- No "fix my previous commit" commits in a PR: squash them away.
- Branch from `dev`; dev is updated with `merge --ff-only`, so rebase
  on dev before asking for merge.

## 5. Testing expectations

- Before every commit: `make` in platform/ builds all enabled cams with
  no new warnings.  For a module, also check its `.dep` against cam
  `.sym` files.  Building modules from a cam dir can use stale modules:
  `make clean` in modules/ when module code changed.
- GUI-only changes can be tested in qemu.  Anything touching hardware,
  timing, or Canon tasks needs a physical cam too; qemu emulation
  isn't representative there.
- Boot / bootloader / installer changes: extensive qemu testing across
  Digic generations before any physical cam.
- Say honestly in the commit or PR what was and wasn't tested.
- Installing a core build on a cam means `autoexec.bin` *and*
  `ML/MODULES/<MODEL>_<FW>.sym` from the same build: modules link to
  core by the addresses in that file.  A stale one makes module calls
  jump into the wrong code (hangs, crashes far from the change).  The
  loader now refuses modules when the file's `ml_build_stamp` doesn't
  match the running autoexec.bin.

## 6. LLM policy (must read: LLM_POLICY.md)

- Tell the ML team which parts of a contribution were LLM produced or
  LLM guided.
- LLM generated code of substantial size (more than ~15 lines) is not
  accepted.  Small mechanical edits are OK.  For anything larger, the
  human contributor must understand it and write their own code; LLM
  output can be a reference or a prototype, not the submission.
- When an LLM works in this repo it should therefore: keep changes
  small and reviewable, clearly label prototype code as such in commit
  messages, and remind the user before they open a PR.

## 7. Checklist for a change

1. Which cams does it affect?  Gate with FEATURE_ / CONFIG_ flags in
   per-cam headers; default off if risky.
2. Does it fit low mem cams?  Measure size (`arm-none-eabi-size`,
   autoexec.bin size) before and after.
3. Builds: `make` in platform/ (all cams), module builds, no warnings.
4. Comments explain why, and the camera behaviour relied on.
5. Commit subject has an area prefix; body explains why and testing.
6. LLM involvement disclosed.
