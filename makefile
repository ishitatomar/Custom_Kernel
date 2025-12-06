# Compiler flags
CFLAGS = -m32 -ffreestanding -nostdlib -fno-pie -g -Wall -Wextra -std=c99
# Linker flags (with the -m elf_i386 fix from before)
LDFLAGS = -m elf_i386 -T linker.ld -nostdlib
# Assembler flags
ASFLAGS = -f elf32

# List of all object files
OBJS = boot.o kernel.o interrupts.o

# Default target
all: myos.bin

# Build and run with QEMU
run: myos.bin
	qemu-system-i386 -kernel myos.bin

# Link the final kernel
myos.bin: $(OBJS)
	ld $(LDFLAGS) -o myos.bin $(OBJS)

# Compile C code.
# We add dependencies on .h files so 'make' rebuilds if they change.
kernel.o: kernel.c interrupts.h
	gcc $(CFLAGS) -c kernel.c -o kernel.o

# Assemble the assembly files
interrupts.o: interrupts.S
	nasm $(ASFLAGS) interrupts.S -o interrupts.o

boot.o: boot.S
	nasm $(ASFLAGS) boot.S -o boot.o

# Clean up
clean:
	rm -f *.o myos.bin

.PHONY: all run clean