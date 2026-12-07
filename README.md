# MemLens: Process Memory Topography Visualizer

MemLens is a Linux-only C11 process memory monitor for the GUB CSE-402 Operating System Lab. It reads `/proc/<pid>/maps`, `status`, `stat`, and `comm` to present mapped regions, resident pages, page-fault counters, and virtual address gaps. The deterministic workload demonstrates heap growth, untouched demand-paged mappings, page faults, and de-allocation.

## Install

Install directly from the public repository:

```sh
curl -fsSL https://raw.githubusercontent.com/gokawsar/memlens/main/install.sh | bash
```

The installer compiles with GCC and installs to `~/.local/bin` without `sudo` or `make`.

## Lab Demo

```sh
memlens --demo
```

The workload is also available on its own with `./memlens-churn`. Attach to a process with `memlens <pid>`, use `memlens --once <pid>` for a text snapshot, or run `memlens` to open the process picker. Press `q` to exit the live display.

## Live Display Keys

- `q`: quit and restore the terminal
- `p`: pick a different process
- `Space`: pause or resume sampling
- `j` / `k`: select the next or previous mapping; the selected row is marked with `>`
- `a`: switch between Unicode and ASCII borders/graph characters
- `s`: switch table order between address and largest mapping first
- `f`: show or hide mapping changes
- `b`: reset added/freed totals to zero

The display calls virtual size the process's reserved address space and RSS the memory currently resident in RAM. Minor page faults do not require disk I/O; major faults do. Map letters are explained on screen. Virtual gaps are unused address ranges, not physical-memory fragmentation.

The formal lab report and slide-generation prompt are in `resources/`.

Build locally with `make`; install both programs with `make install`.