/* Second step of the module's gc link (Makefile): merge the one
 * section per function / object that --gc-sections needs back into one
 * of each kind.  ML's TCC loader reserves 10 kB more per section that
 * has relocations (tcc/tccrun.c, tcc_relocate()), and module.c mallocs
 * it all at once: with ~550 such sections that was ~5.5 MB.
 *
 * Sections not named here (.module_strings, which module.c loads by
 * name, .ARM.attributes...) keep their names. */
SECTIONS
{
    .text   : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data   : { *(.data .data.*) }
    .bss    : { *(.bss .bss.* COMMON) }
}
