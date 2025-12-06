; boot.S - The 32-bit assembly bootloader
; This file sets up the computer so it can run our C code.

; We must tell the bootloader where our kmain function is in C.
extern kmain

; 'bits 32' tells the assembler we are in 32-bit protected mode.
bits 32

; This 'multiboot' header is a standard way to make
; bootloaders like GRUB recognize our kernel.
section .multiboot
    MBOOT_HEADER_MAGIC  equ 0x1BADB002  ; The magic number
    MBOOT_HEADER_FLAGS  equ 0x00        ; No extra flags
    MBOOT_CHECKSUM      equ -(MBOOT_HEADER_MAGIC + MBOOT_HEADER_FLAGS)
    dd MBOOT_HEADER_MAGIC
    dd MBOOT_HEADER_FLAGS
    dd MBOOT_CHECKSUM

; This is the code that actually runs.
section .text
global start

start:
    ; The bootloader has already put us in 32-bit mode.
    ; We just need to set up a 'stack' so our C functions can work.
    ; The stack is a temporary area of memory for function calls.
    mov esp, stack_top  ; Point the stack pointer to the top of our new stack

    ; We are all set up. Time to call our C kernel!
    call kmain

    ; If kmain ever returns (it shouldn't), we just halt the CPU.
    cli
.hang:
    hlt
    jmp .hang

; This is our stack. We reserve 16KB for it.
section .bss
align 16
stack_bottom:
    resb 16384 ; 16KB
stack_top: