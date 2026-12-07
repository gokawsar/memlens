# z.ai Presentation Prompt: MemLens

Create a polished, academically appropriate 10-slide presentation for a Green University of Bangladesh CSE-402 Operating System Lab project. The exact project title is **MemLens: Process Memory Topography Visualizer**. The presentation is for an undergraduate technical audience and must use concise, accurate language. Do not invent measurements, source code behavior, or implementation results.

## Visual Direction

- Use a dark terminal-inspired canvas with high-contrast text, restrained green/cyan/amber highlights, and clear data visualization.
- Use a consistent monospaced style for addresses, commands, counters, and code, paired with a highly legible sans-serif for explanations.
- Favor diagrams, mapping strips, small terminal excerpts, and measured comparisons over decorative illustrations.
- Keep each slide focused on one idea, preserve comfortable margins, and ensure text remains readable when projected.
- Do not use marketing language, unnecessary animation, or unsupported claims.

## Project Facts

- Student: MD KAWSAR AHMED, ID 222002131.
- Green University of Bangladesh, Department of Computer Science and Engineering.
- B.Sc. in CSE (Day), Fall 2026; Operating System Lab, CSE-402; Section 232_D7.
- Course teacher: Md. Solaiman Mia.
- Linux-only C11 implementation using `/proc`; no third-party runtime dependencies.
- `memlens.c` collects process data and renders snapshots/live comparisons. `churn.c` provides a four-phase memory workload.
- Phase 2 maps 24 MB anonymously without touching it. A captured sample showed `VmSize: 33628 kB`, `VmRSS: 7832 kB`, and `MinFlt: 5215`.
- A later page-touch sample for the same workload showed `VmRSS: 32408 kB`, `MinFlt: 10878`, and `MajFlt: 0` while the 24 MB mapping remained present.
- The measured RSS increase between those samples was 24,576 kB. Minor-fault counts depend on kernel behavior and sample timing.
- Virtual address gaps are labeled as `Virtual Gaps`; they are not described as physical fragmentation.

## Ten-Slide Outline

### Slide 1 — Project Title

Show the exact title, course, university, department, student name and ID, section, semester, and course teacher. Use a compact terminal-inspired title treatment.

### Slide 2 — Operating System Context

Introduce process address spaces, virtual memory, resident memory, page frames, and page faults. Show the relationship between virtual mappings and physical residency without conflating the two.

### Slide 3 — Problem and Motivation

Explain why `/proc` values and memory-map entries are useful for observing process behavior, and why sampled measurements need careful interpretation.

### Slide 4 — Objectives and Scope

Present the Linux-only scope, C11 implementation, `/proc` collection, region classification, snapshot comparison, and deterministic workload.

### Slide 5 — Architecture and Data Flow

Diagram CLI or picker input flowing through the `/proc` collector, region and paging analysis, diff engine, and snapshot/TUI presentation. Include `memlens.c` and `churn.c` as the two flat-root programs.

### Slide 6 — Demand Paging and Page-Fault Verification

Make this a dedicated evidence slide. Contrast the untouched 24 MB anonymous mapping sample (`VmSize 33628 kB`, `VmRSS 7832 kB`, `MinFlt 5215`) with the later page-touch sample (`VmRSS 32408 kB`, `MinFlt 10878`, `MajFlt 0`). State the observed 24,576 kB RSS increase and note that minor-fault counts depend on the kernel and sampling interval.

### Slide 7 — Address-Space Topography and Diffing

Show the region classes `TEXT/CODE`, `DATA/BSS`, `HEAP`, `STACK`, `SHARED LIB`, `ANON/MMAP`, and `VDSO/VVAR`. Illustrate `+NEW`, `-FREED`, `+GROW`, `-SHRINK`, and `~PERM`; distinguish virtual gaps from physical-memory fragmentation.

### Slide 8 — Live `memlens --demo` Walkthrough

Present the four workload phases: heap expansion, untouched anonymous mapping, page-by-page writes, and de-allocation. Show the command `memlens --demo` and explain that the launcher starts and later reaps the workload process.

### Slide 9 — Evaluation and Limitations

Summarize warning-free GCC build, Linux `/proc` testing, 4 KiB page size on the test host, permission-denied and invalid-PID behavior, sampling limitations, and heuristic mapping classification.

### Slide 10 — Conclusion and Questions

Conclude that MemLens makes virtual memory, demand paging, page faults, RSS growth, and allocation changes observable in a Linux lab. End with a concise questions prompt and the project title.

## Accuracy Requirements

- Preserve the project title exactly.
- Present captured values as samples, not universal constants.
- Do not call virtual address gaps fragmentation.
- Do not claim that every virtual page is resident before it is accessed.
- Keep all student and course metadata exactly as listed above.