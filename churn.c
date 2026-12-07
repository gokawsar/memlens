#define _GNU_SOURCE
#include <malloc.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define CHUNK_SIZE (32U * 1024U)
#define CHUNK_COUNT 192U
#define MAP_SIZE (24U * 1024U * 1024U)

static volatile sig_atomic_t keep_running = 1;

static void stop_workload(int signal_number)
{
    (void)signal_number;
    keep_running = 0;
}

static void wait_seconds(unsigned int seconds)
{
    // ektu sleep dei jate phase gula screen e dekha jay
    struct timespec remaining = {(time_t)seconds, 0};
    while (keep_running && nanosleep(&remaining, &remaining) != 0) { }
}

static void announce_phase(int quiet, unsigned int phase, const char *description)
{
    if (!quiet && isatty(STDOUT_FILENO)) {
        printf("MemLens churn PID %ld | Phase %u: %s\n", (long)getpid(), phase, description);
        fflush(stdout);
    }
}

int main(int argc, char **argv)
{
    int quiet = argc > 1 && strcmp(argv[1], "--quiet") == 0;
    unsigned char *chunks[CHUNK_COUNT] = {0};
    unsigned char *mapping = MAP_FAILED;
    (void)signal(SIGTERM, stop_workload);
    (void)signal(SIGINT, stop_workload);

    while (keep_running) {
        announce_phase(quiet, 1, "heap expansion with touched 32 KB allocations");
        for (size_t i = 0; i < CHUNK_COUNT && keep_running; i++) {
            chunks[i] = malloc(CHUNK_SIZE);
            if (!chunks[i]) break;
            memset(chunks[i], (int)(i & 0xff), CHUNK_SIZE);
        }
        wait_seconds(3);
        if (!keep_running) break;

        announce_phase(quiet, 2, "untouched 24 MB anonymous mapping (demand paging)");
        mapping = mmap(NULL, MAP_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        wait_seconds(3);
        if (!keep_running) break;

        announce_phase(quiet, 3, "touching one byte per 4 KB page");
        if (mapping != MAP_FAILED) {
            // 4kb page size diye vag kori frame ber korte, prottek page e ekta write
            for (size_t offset = 0; offset < MAP_SIZE && keep_running; offset += 4096) mapping[offset] = (unsigned char)(offset >> 12);
        }
        wait_seconds(3);
        if (!keep_running) break;

        announce_phase(quiet, 4, "unmapping and freeing allocations");
        if (mapping != MAP_FAILED) { (void)munmap(mapping, MAP_SIZE); mapping = MAP_FAILED; }
        for (size_t i = 0; i < CHUNK_COUNT; i++) { free(chunks[i]); chunks[i] = NULL; }
        (void)malloc_trim(0);
        wait_seconds(3);
    }

    if (mapping != MAP_FAILED) (void)munmap(mapping, MAP_SIZE);
    for (size_t i = 0; i < CHUNK_COUNT; i++) free(chunks[i]);
    (void)malloc_trim(0);
    return 0;
}