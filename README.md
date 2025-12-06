Bare-Metal OS Kernel Simulation
This project is a bare-metal operating system kernel simulation written entirely in C. It is designed to run without any underlying operating system and directly interacts with hardware to visualize fundamental OS concepts in a text-based interface.

The simulation serves as an educational tool to demonstrate process management, CPU scheduling algorithms, resource allocation, and deadlock handling in a dynamic, interactive environment.

✨ Features
Process Management: Simulates multiple processes with their own Process Control Blocks (PCBs), tracking states like Ready, Running, Blocked, and Terminated.

CPU Scheduling: Implements and allows real-time switching between two classic scheduling algorithms:

Round Robin (RR): Fair-share scheduling where each process gets a time quantum.

Priority Scheduling: The highest priority process is always chosen to run.

Resource Management: Manages a pool of shared resources (e.g., CPU, Memory, Disk) that can be requested and released by processes.

Deadlock Handling: Features two distinct modes to demonstrate deadlock management:

Safe Mode (Avoidance): Uses the Banker's Algorithm to ensure the system never enters an unsafe state, preventing deadlocks.

Deadlock Mode (Detection & Recovery): Allows deadlocks to occur and demonstrates a recovery mechanism by preempting resources.

Memory Management Simulation: Includes a simplified simulation of paging, tracking page faults and their impact on process states.

Direct Hardware Interaction:

Renders all graphics directly to the VGA memory buffer (0xB8000).

Reads user input directly from the PS/2 keyboard controller ports.

Interactive UI: A dynamic text-based interface displays the process list, resource status, and system statistics in real time.

🚀 Getting Started
This is a bare-metal program and cannot be compiled like a standard desktop application. It requires a cross-compiler toolchain to build a bootable binary.

Prerequisites
An i686-elf cross-compiler (includes i686-elf-gcc, i686-elf-ld, etc.).

An assembler like NASM.

An emulator like QEMU or Bochs to run the kernel.

Build & Run
Create a Bootloader: You need a small assembly file (boot.asm) to set up the environment (e.g., GDT, stack) and call the kernel_main function.

Create a Linker Script: A linker script (linker.ld) is required to tell the linker where to place the code in memory.

Compile the Code:

Bash

# Assemble the bootloader
nasm -f elf32 boot.asm -o boot.o

# Compile the C kernel code
i686-elf-gcc -c kernel.c -o kernel.o -std=gnu99 -ffreestanding -O2 -Wall -Wextra

# Link the object files to create the final binary
i686-elf-gcc -T linker.ld -o myos.bin -ffreestanding -O2 -nostdlib boot.o kernel.o -lgcc
Run with QEMU:

Bash

# Run the compiled kernel in the QEMU emulator
qemu-system-i386 -kernel myos.bin
⌨️ Controls
You can control the simulation in real time using the following keyboard commands:

Key	Action
R	Switch to Round Robin scheduling.
P	Switch to Priority scheduling.
D	Toggle between Safe Mode and Deadlock Mode.
N	Create a New Process (preset or custom).
T	Terminate (Kill) a process by its name.
H	Toggle the on-screen Help text.
X	Reset the entire simulation.

Export to Sheets
When creating or killing a process, the kernel will pause and prompt you for input.

🏛️ Code Structure
The entire simulation is contained within a single C file, organized as follows:

Definitions & Data Structures: All global variables and core structures like pcb_t, resource_t, and various enum types are defined at the top.

Hardware Abstraction: Inline assembly functions (inb, outb) and VGA functions (vga_print, vga_clear) provide a simple interface to the hardware.

Core OS Logic: Contains the implementations of the Banker's Algorithm (is_safe_state), scheduling algorithms (schedule_round_robin, schedule_priority), and resource handlers.

UI & Display: A set of draw_* functions are responsible for rendering the different components of the text-based interface.

Main Kernel Loop: The kernel_main function initializes the system and contains the infinite loop that drives the simulation tick, input handling, and screen updates.
