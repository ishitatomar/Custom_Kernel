/*
 * linker.ld - The Linker Script
 * This tells the 'ld' program how to combine boot.o and kernel.o
 * into our final 'myos.bin' file.
 */

/* We are a 32-bit executable */
ENTRY(start)
OUTPUT_FORMAT(elf32-i386)

/*
 * We must load our kernel at the 1MB (0x100000) mark.
 * This is a standard in OS development, as the
 * memory below 1MB is reserved for hardware.
 */
SECTIONS {
    /* Load at 1 Megabyte */
    . = 1M;

    /* Put the bootloader's .text (code) section first */
    .text : {
        *(.multiboot)  /* Put the multiboot header at the very start */
        *(.text)      /* Put all other .text code after it */
    }

    /* Put all other read-only data */
    .rodata : {
        *(.rodata)
    }

    /* Put all initialized data */
    .data : {
        *(.data)
    }

    /* Put all uninitialized data (like our stack) */
    .bss : {
        *(.bss)
    }
}