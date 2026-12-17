/*
 * patchshm: provides patch_instruction() for modules built against a newer
 * core (e.g. a standalone sd_uhs.mo), on cores that only export apply_patches().
 * All modules are linked together at load time, so the other module finds it here.
 *
 * Generated with Anthropic Claude (see LLM_POLICY.md). GPL-2.0-or-later.
 */

#include <module.h>
#include <dryos.h>
#include <patch.h>

int patch_instruction(uintptr_t addr, uint32_t old_instr, uint32_t new_instr, const char *description)
{
    struct patch p = {
        .addr = (uint8_t *) addr,
        .old_value = old_instr,
        .new_value = new_instr,
        .size = 4,
        .description = description,
        .is_instruction = 1,
    };
    return apply_patches(&p, 1);
}

static unsigned int patchshm_init()
{
    return 0;
}

static unsigned int patchshm_deinit()
{
    return 0;
}

MODULE_INFO_START()
    MODULE_INIT(patchshm_init)
    MODULE_DEINIT(patchshm_deinit)
MODULE_INFO_END()
