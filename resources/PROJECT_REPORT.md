# MemLens: Process Memory Topography Visualizer

## Title Page

**Green University of Bangladesh**  
**Department of Computer Science and Engineering**  
**Operating System Lab Project Report**

| Particular | Information |
|---|---|
| Project Title | MemLens: Process Memory Topography Visualizer |
| Student Name | MD KAWSAR AHMED |
| Student ID | 222002131 |
| Program | B.Sc. in CSE (Day) |
| Semester | Fall 2026 |
| Course Title and Code | Operating System Lab (CSE-402) |
| Section | 232_D7 |
| Course Teacher | Md. Solaiman Mia |

### Lab Project Status

| Project component | Status |
|---|---|
| Linux `/proc` process collector | Implemented and tested |
| Virtual-region classification and gap analysis | Implemented and tested |
| Snapshot comparison and interactive display | Implemented |
| Four-phase memory workload | Implemented and observed |
| Build and user-local installation | Verified |
| Runtime permission and invalid-PID handling | Verified |

## Table of Contents

1. Chapter 1: Introduction
   1.1 Overview
   1.2 Motivation
   1.3 Problem Definition
   1.3.2 Complex Engineering Problem
   1.4 Objectives
   1.5 Application
2. Chapter 2: Design and Implementation
   2.1 Introduction
   2.2 Architecture
   2.3 Core Components
   2.4 Algorithms
3. Chapter 3: Performance Evaluation
   3.1 Linux Environment
   3.2 Testing
   3.2.1 Static Layout
   3.2.2 Demand Paging and Dynamic Growth/De-Allocation
   3.2.3 Permission and Invalid PID Handling
   3.3 Discussion
4. Chapter 4: Conclusion
   4.1 Discussion
   4.2 Limitations
   4.3 Future Work
5. References

# Chapter 1: Introduction

## 1.1 Overview

MemLens is a Linux-only process memory visualizer written in C11. It reads the Linux `/proc` pseudo-filesystem to display a process's virtual memory mappings, resident memory, page-fault counters, and mapped-region classifications. Its interactive terminal interface presents a compact address-space overview and compares successive snapshots. A separate deterministic workload changes heap and anonymous mapping state so that Operating System concepts can be observed directly.

## 1.2 Motivation

Virtual memory is central to process isolation, demand paging, dynamic allocation, and efficient use of physical memory. These mechanisms are often introduced through diagrams and static examples. MemLens connects those concepts to live kernel process data, allowing a learner to compare virtual size with resident size and to observe how mappings and page faults change during execution.

## 1.3 Problem Definition

A process's memory layout is distributed across several kernel interfaces. A useful teaching tool must combine mapping ranges and permissions with process-level memory counters, handle process names safely when parsing `/proc/<pid>/stat`, and distinguish reserved virtual address space from resident physical pages. It must also communicate mapping changes without describing virtual address gaps as physical-memory fragmentation.

### 1.3.2 Complex Engineering Problem

The project addresses the following engineering considerations:

- **P1 — Knowledge:** The implementation applies process address-space, virtual-memory, paging, allocation, and Linux `/proc` concepts.
- **P2 — Range of conflicting requirements:** The display balances detail with a compact terminal layout, while tracking live data without stopping the inspected process.
- **P3 — Analysis:** The tool correlates mapping ranges, permissions, RSS, and page-fault counters across successive observations.
- **P4 — Familiarity:** `/proc` formats and process behavior vary with kernel versions, process state, and access permissions.
- **P5 — Codes and standards:** The code uses C11 and Linux/POSIX interfaces and builds with GCC warning checks.
- **P6 — Stakeholders:** Students and instructors need readable, reproducible evidence of Operating System behavior.
- **P7 — Consequences:** Process inspection is subject to permissions and process lifetime; the tool reports inaccessible or exited targets instead of treating them as valid snapshots.

## 1.4 Objectives

- Read process identity, state, virtual size, resident size, and page-fault counters from `/proc`.
- Parse and classify memory mappings with their address ranges and permissions.
- Calculate mapped-region totals and virtual gaps while keeping virtual address sparsity distinct from physical fragmentation.
- Display changes between snapshots, including new, freed, resized, and permission-changed regions.
- Demonstrate heap growth, demand paging, page faults, resident-page growth, and de-allocation with a repeatable workload.
- Provide a warning-free, dependency-free Linux C11 build and user-local installation path.

## 1.5 Application

MemLens is intended for Operating System laboratory demonstrations, process-memory inspection, and introductory analysis of Linux virtual-memory behavior. Its snapshot mode also provides reproducible textual evidence for reports and laboratory records.

# Chapter 2: Design and Implementation

## 2.1 Introduction

The project is implemented as two C programs. `memlens.c` contains the command-line interface, `/proc` parser, region classifier, snapshot comparison, process picker, and terminal display. `churn.c` is a controlled workload that repeatedly creates and removes memory allocations. The Makefile builds and installs both executables without third-party libraries.

## 2.2 Architecture

MemLens follows a collection, analysis, and presentation flow:

1. The command-line layer selects a PID, starts the process picker, or launches the demonstration workload.
2. The collector reads `/proc/<pid>/comm`, `status`, `stat`, and `maps` into a dynamically allocated snapshot.
3. The analyzer classifies mappings, totals segment sizes and counts, calculates virtual gaps, and compares current mappings with the previous snapshot.
4. The presenter prints a one-time report or draws the interactive terminal interface. The live view retains a baseline snapshot, the previous snapshot, and the current snapshot.

The workload uses ordinary allocations below the typical glibc `mmap` threshold for heap growth. It separately reserves an untouched anonymous mapping, touches one location per 4 KiB page, then releases the mapping and heap allocations.

## 2.3 Core Components

### Process statistics and fault counters

`status` provides `State`, `VmSize`, and `VmRSS`. The `stat` parser locates the last closing parenthesis before tokenizing fields, so spaces or parentheses within the process command name do not shift the counters. The relevant parser logic is:

```c
if (fgets(line, sizeof(line), file) && (right = strrchr(line, ')')) != NULL) {
    char *token = strtok(right + 1, " \t\n");
    while (token) {
        if (field == 10) snap->minflt = strtoul(token, NULL, 10);
        if (field == 12) snap->majflt = strtoul(token, NULL, 10);
        field++;
        token = strtok(NULL, " \t\n");
    }
}
```

Resident 4 KiB page frames are estimated from `VmRSS` using the runtime page size obtained through `sysconf(_SC_PAGESIZE)`. The report labels the current system's page size as 4 KB.

### Mapping classification and gaps

Each maps entry stores its start and end address, byte size, file offset, permissions, segment name, and mapping path. Regions are read in address order and assigned to `TEXT/CODE`, `DATA/BSS`, `HEAP`, `STACK`, `SHARED LIB`, `ANON/MMAP`, or `VDSO/VVAR`. The displayed virtual-gap total is the sum of address differences between neighboring user-space mappings. The special high-address Linux vsyscall entry is not treated as an ordinary user-space boundary. Virtual gaps are not presented as physical fragmentation.

### Snapshot differences and terminal interface

The live view compares mappings by start address and path. It marks additions, removals, size changes, and permission changes; removed mappings remain as short-lived ghost rows. The baseline key resets cumulative allocation counters. The terminal renderer checks the current dimensions, clips strings by display columns, recognizes UTF-8 width and ANSI color sequences, and writes each frame as one buffer. ASCII mode substitutes plain box borders and graph characters.

## 2.4 Algorithms

### Algorithm 1: `/proc` Parsing, Paging, and Virtual Gap Analysis

```text
INPUT: process identifier pid
OPEN /proc/pid/comm and record the process name when readable
OPEN /proc/pid/status
    read State, VmSize, and VmRSS
OPEN /proc/pid/stat
    locate the final ')' to skip the parenthesized process name
    tokenize from field 3 and record minflt at field 10 and majflt at field 12
OPEN /proc/pid/maps
FOR each mapping line in address order
    parse start, end, permissions, offset, and optional path
    calculate size = end - start
    classify the mapping and append it to the dynamic region array
FOR each adjacent pair of user-space mappings
    add next.start - current.end when the addresses leave an unmapped interval
page_frames = VmRSS_kB / (runtime_page_size / 1024)
RETURN the snapshot or a readable access/lifetime error
```

### Algorithm 2: Real-Time Snapshot Diff Engine

```text
INPUT: baseline S0, previous snapshot S_prev, current snapshot S_curr
IF S0 has not been recorded
    store a copy of S_curr as S0
FOR each region old in S_prev
    find a region now in S_curr with the same start address and path
    IF no match exists
        mark old as -FREED, add a six-tick ghost row, and increase FREE
    ELSE
        IF size changed, mark +GROW or -SHRINK and record the signed byte delta
        IF permissions changed, mark ~PERM
FOR each region now in S_curr
    IF no matching region exists in S_prev
        mark +NEW and increase ALLOC by its mapped size
NET = cumulative ALLOC - cumulative FREE since the baseline reset
S_prev = copy(S_curr)
```

# Chapter 3: Performance Evaluation

## 3.1 Linux Environment

The project was built and tested on Linux kernel `7.1.9-arch1-2` using GCC `16.2.1`. The system page size was 4096 bytes. Both C programs compile with `-O2 -std=c11 -Wall -Wextra` and no compiler warnings. Installation was tested in the user's `~/.local/bin` directory without elevated privileges.

## 3.2 Testing

### 3.2.1 Static Layout

The following excerpt was captured from `memlens --once 83034` while the workload's anonymous mapping was reserved but untouched:

```text
MemLens: Process Memory Snapshot
PID: 83034  Name: memlens-churn  State: S (sleeping)
VmSize: 33628 kB  VmRSS: 7832 kB (1958 physical pages)
MinFlt: 5215  MajFlt: 0  Regions: 26  Virtual Gaps: 46346827173888 bytes  Page: 4KB
000055d56357f000-000055d563b98000  6.1M      rw-p  HEAP       [heap]
00007f5064c00000-00007f5066400000  24.0M     rw-p  ANON/MMAP  [anonymous]
```

The snapshot distinguishes the 24.0 MB virtual anonymous mapping from the process's resident set. The process also has a 6.1 MB heap mapping. The gap metric is labeled as virtual address space and is not interpreted as physical-memory fragmentation.

### 3.2.2 Demand Paging and Dynamic Growth/De-Allocation Using `churn`

The workload cycles through four phases. Phase 1 allocates and touches 192 blocks of 32 KB (approximately 6 MB). Phase 2 maps 24 MB without writing to it. Phase 3 writes once per 4 KiB page. Phase 4 unmaps the large region, frees the blocks, and calls `malloc_trim(0)`.

For the same PID, the captured phase-2 values were `VmSize: 33628 kB`, `VmRSS: 7832 kB`, and `MinFlt: 5215`. The later page-touch sample from the same workload showed:

```text
VmSize: 33628 kB  VmRSS: 32408 kB (8102 physical pages)
MinFlt: 10878  MajFlt: 0
000055d56357f000-000055d563b98000  6.1M      rw-p  HEAP       [heap]
00007f5064c00000-00007f5066400000  24.0M     rw-p  ANON/MMAP  [anonymous]
```

The observed RSS increased by 24,576 kB while the 24 MB mapping remained present. The minor-fault counter increased by 5,663 between the paired samples, while the major-fault counter remained zero. The nominal mapping contains 6,144 4 KiB pages; actual minor-fault counts can vary with kernel fault handling and sampling time. The fourth phase releases the anonymous mapping and heap allocations, which can be observed as mapping removals and heap shrinkage in the live comparison view.

### 3.2.3 Permission and Invalid PID Handling

On this host, `memlens --once 1` returned `Permission denied` without crashing. An invalid PID (`2147483647`) returned `No such file or directory`. The live interface distinguishes inaccessible processes from processes that have exited and allows the operator to choose another PID.

## 3.3 Discussion

The workload demonstrates why virtual size and resident size are different measurements. Reserving an anonymous region changes the process's mapped virtual space without immediately requiring resident pages. Writing to each page causes a measurable RSS increase and minor page faults. Freeing allocations changes the mapping layout again. These measurements provide direct evidence for demand paging and dynamic memory management while preserving the distinction between virtual address-space gaps and physical frames.

# Chapter 4: Conclusion

## 4.1 Discussion

MemLens combines Linux process metadata and mapping details into a single C11 learning tool. The accompanying workload makes heap allocation, demand paging, page faults, and de-allocation observable through repeatable measurements. The snapshot mode supports simple laboratory evidence capture, while the live display emphasizes region changes over time.

## 4.2 Limitations

The tool depends on Linux `/proc` formats and can only inspect data permitted by the active user's credentials and kernel configuration. Measurements are sampled rather than synchronized with the target process, so short-lived mappings can appear or disappear between frames. Region classification is heuristic and based on permissions and mapping names. RSS page conversion reflects the host page size, while the demonstration workload specifically uses 4 KiB page increments.

## 4.3 Future Work

Future extensions may add exportable machine-readable snapshots, optional filtering by mapping type, more precise executable/data classification using ELF metadata, and repeatable automated tests across different Linux kernels and architectures.

# References

1. A. Silberschatz, P. B. Galvin, and G. Gagne, *Operating System Concepts*, 10th ed., Wiley, 2018.
2. A. S. Tanenbaum and H. Bos, *Modern Operating Systems*, 4th ed., Pearson, 2015.
3. Linux man-pages project, `proc(5)`, Linux manual page.
4. GNU Project, *The GNU C Library Reference Manual*, memory allocation and process information sections.