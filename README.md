
**Custom Operating System Kernel – Fair Scheduling, Deadlock Handling & Memory Management**

This project focuses on designing and developing a **custom operating system kernel** that demonstrates the core concepts of operating systems in a simple and practical way. Modern OS kernels like Linux and Windows are powerful but extremely complex, making it difficult for students to understand their internal mechanisms.
This project aims to build a **minimal but educational kernel** that clearly shows how process scheduling, memory management, synchronization, deadlock handling, and file systems work.

## **📌 Project Overview**

The kernel demonstrates:

* Process creation and management
* Fair CPU scheduling
* Deadlock handling (prevention, avoidance, detection)
* Memory management (segmentation, paging, demand paging)
* Synchronization using semaphores
* Basic file system and storage management
* Interrupt and exception handling
* System calls for user programs

The project follows a modular architecture so that each component (scheduler, memory manager, file system, etc.) can be developed and tested independently.

## **🎯 Project Goals**

The kernel aims to demonstrate the following:

* A booting custom kernel built using **C and Assembly**
* A **fair scheduler** ensuring equal CPU time for all processes
* Deadlock handling:

  * Prevention techniques
  * Safe state checking for avoidance
  * Simple detection mechanism
* Memory management:

  * Segmentation
  * Paging
  * Demand paging
  * Page replacement (FIFO, LRU)
* Synchronization using semaphores
* A simple educational **file system** with directories and free space management
* Disk scheduling algorithms: FCFS, SSTF, SCAN
* Interrupt handling and exception safety
* System calls for process, memory, and file services
* Performance testing using CPU-bound and I/O-bound workloads

## **🧠 Motivation**

Popular OS kernels implement highly optimized but complex mechanisms such as multiprocessor scheduling, layered file systems, virtual memory, and sophisticated deadlock detection.
This complexity makes them difficult to study.

Existing educational kernels (like xv6, Minix) provide helpful insight but usually do not focus deeply on:

* Deadlocks
* Disk scheduling
* File system details
* Memory replacement algorithms

This project expands on these concepts in a smaller, simpler, and more understandable kernel.

## **🛠️ Project Approach**

* **Bootloader** written in Assembly
* **Kernel core** written in C for portability and clarity
* Modular design for easier testing and modifications
* Implementation of PCBs, context switching, and scheduling
* Memory design with paging + segmentation
* File system and disk scheduling for storage management
* System call interface for user programs
* Logging and debugging tools for testing kernel behavior

## **📌 Milestones**

1. Bootloader development
2. Kernel core setup with segmentation and paging
3. Process management (PCB, context switching)
4. Fair scheduler + deadlock handling system
5. Full memory management with paging & replacement
6. File system + disk scheduling
7. System calls implementation
8. Interrupt & exception handling
9. Benchmarking and testing

## **📦 Deliverables**

* Fully working custom kernel
* Fair CPU scheduler implementation
* Deadlock handling system
* Memory management with segmentation, paging & replacement
* Simple educational file system
* Disk scheduling algorithms
* Testing results (turnaround time, CPU usage, fairness)

## **🧩 Assumptions**

* Tools like **GCC**, **NASM**, and debugging tools are available
* A system with sufficient resources for kernel compilation
* Access to reference materials (books, docs, research papers)
* Project does not rely on virtualization or visualization tools

## **📚 References**

* Tanenbaum, A. S., & Bos, H. — *Modern Operating Systems*
* Silberschatz, Galvin & Gagne — *Operating System Concepts*
* xv6 OS documentation
* Linux kernel documentation
* OSDev.org community resources
