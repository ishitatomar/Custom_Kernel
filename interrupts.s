; interrupts.S - Assembly stubs for interrupt handling.

bits 32

; --- IDT Loader ---
; This function is called from C to load our IDT.
global idt_load
idt_load:
    ; The C code passed a pointer to our IDTPtr struct.
    ; It's on the stack at [esp+4].
    mov eax, [esp+4]
    lidt [eax]  ; Load the IDT register.
    ret

; --- Keyboard Interrupt Stub (IRQ 1, remapped to 33) ---

; We tell C that our C-function 'keyboard_handler' exists.
extern keyboard_handler

; We tell the linker that 'isr_stub_33' is a global function.
global isr_stub_33
isr_stub_33:
    ; 1. Save all registers so we don't corrupt the
    ;    program that was running.
    pusha

    ; 2. Call our C handler.
    call keyboard_handler

    ; 3. Restore all registers.
    popa
    
    ; 4. Send "End of Interrupt" to the PIC.
    ;    If we don't do this, we'll never get another
    ;    keyboard interrupt.
    mov al, 0x20
    out 0x20, al

    ; 5. Return from the interrupt.
    iret