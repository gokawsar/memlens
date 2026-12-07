#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define REGION_LIMIT 8192
#define PATH_LIMIT 512
#define FRAME_LIMIT 65536
#define GRAPH_SIZE 60
#define GHOST_TICKS 6

static const char *segment_names[] = {"TEXT/CODE", "DATA/BSS", "HEAP", "ANON/MMAP", "SHARED LIB", "STACK", "VDSO/VVAR"};
static const char segment_codes[] = {'T', 'D', 'H', 'A', 'L', 'S', 'V'};

typedef struct {
    unsigned long start;
    unsigned long end;
    unsigned long size;
    unsigned long offset;
    char perms[5];
    char segment[16];
    char path[PATH_LIMIT];
    char diff[16];
    long delta;
} Region;

typedef struct {
    Region *items;
    size_t count;
    char name[256];
    char state[32];
    unsigned long vm_size_kb;
    unsigned long vm_rss_kb;
    unsigned long minflt;
    unsigned long majflt;
    unsigned long long gaps;
} Snapshot;

typedef struct {
    unsigned long start;
    unsigned long end;
    char path[PATH_LIMIT];
    char segment[16];
    long delta;
    int ticks;
} Ghost;

static struct termios saved_termios;
static int terminal_active;
static volatile sig_atomic_t resize_pending;
static volatile sig_atomic_t stop_requested;
static int force_ascii;
static int paused;
static int show_diffs = 1;
static int sort_by_size;
static size_t selected_region;
static size_t scroll_offset;
static unsigned long long allocated_total;
static unsigned long long freed_total;
static unsigned long long baseline_allocated;
static unsigned long long baseline_freed;
static unsigned long long rss_history[GRAPH_SIZE];
static size_t history_pos;
static Ghost ghosts[REGION_LIMIT];
static size_t ghost_count;

static void restore_terminal(void)
{
    if (terminal_active) {
        (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_termios);
        (void)write(STDOUT_FILENO, "\033[?25h\033[?1049l", sizeof("\033[?25h\033[?1049l") - 1);
        terminal_active = 0;
    }
}

static void signal_handler(int signo)
{
    if (signo == SIGWINCH) {
        resize_pending = 1;
        return;
    }
    stop_requested = 1;
    if (terminal_active) {
        (void)tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved_termios);
        (void)write(STDOUT_FILENO, "\033[?25h\033[?1049l", sizeof("\033[?25h\033[?1049l") - 1);
        terminal_active = 0;
    }
}

static int utf8_char_width(const unsigned char *text, size_t *bytes)
{
    unsigned int cp;
    if (text[0] < 0x80) {
        *bytes = 1;
        return 1;
    }
    if ((text[0] & 0xe0) == 0xc0 && text[1] != '\0') {
        cp = ((unsigned int)(text[0] & 0x1f) << 6) | (text[1] & 0x3f);
        *bytes = 2;
    } else if ((text[0] & 0xf0) == 0xe0 && text[1] != '\0' && text[2] != '\0') {
        cp = ((unsigned int)(text[0] & 0x0f) << 12) | ((unsigned int)(text[1] & 0x3f) << 6) | (text[2] & 0x3f);
        *bytes = 3;
    } else if ((text[0] & 0xf8) == 0xf0 && text[1] != '\0' && text[2] != '\0' && text[3] != '\0') {
        cp = ((unsigned int)(text[0] & 7) << 18) | ((unsigned int)(text[1] & 0x3f) << 12) | ((unsigned int)(text[2] & 0x3f) << 6) | (text[3] & 0x3f);
        *bytes = 4;
    } else {
        *bytes = 1;
        return 1;
    }
    if ((cp >= 0x300 && cp <= 0x36f) || (cp >= 0xfe00 && cp <= 0xfe0f)) return 0;
    if ((cp >= 0x1100 && cp <= 0x115f) || (cp >= 0x2e80 && cp <= 0xa4cf) ||
        (cp >= 0xac00 && cp <= 0xd7a3) || (cp >= 0xf900 && cp <= 0xfaff) ||
        (cp >= 0xfe10 && cp <= 0xfe6f) || (cp >= 0xff01 && cp <= 0xff60) ||
        (cp >= 0x1f300 && cp <= 0x1faff)) return 2;
    return 1;
}

static size_t utf8_display_width(const char *text)
{
    size_t width = 0;
    const unsigned char *p = (const unsigned char *)text;
    while (*p) {
        if (p[0] == 0x1b && p[1] == '[') {
            p += 2;
            while (*p && !isalpha(*p)) p++;
            if (*p) p++;
            continue;
        }
        size_t bytes = 1;
        width += (size_t)utf8_char_width(p, &bytes);
        p += bytes;
    }
    return width;
}

static void draw_box_line(char *out, size_t cap, const char *content, size_t columns)
{
    size_t used = 0;
    size_t visible = 0;
    int colored = 0;
    const unsigned char *p = (const unsigned char *)content;
    if (cap < 8 || columns < 2) {
        if (cap > 0) out[0] = '\0';
        return;
    }
    out[used++] = force_ascii ? '|' : (char)0xe2;
    if (!force_ascii && cap > 5) { out[used++] = (char)0x94; out[used++] = (char)0x82; }
    while (*p && visible < columns - 2 && used < cap - 5) {
        if (p[0] == 0x1b && p[1] == '[') {
            const unsigned char *end = p + 2;
            while (*end && !isalpha(*end)) end++;
            if (!*end) break;
            size_t control_bytes = (size_t)(end - p) + 1;
            if (control_bytes >= cap - used - 5) break;
            memcpy(out + used, p, control_bytes);
            used += control_bytes;
            colored = !(p[2] == '0' && end == p + 3 && *end == 'm');
            p = end + 1;
            continue;
        }
        size_t bytes = 1;
        int width = utf8_char_width(p, &bytes);
        if (visible + (size_t)width > columns - 2) break;
        memcpy(out + used, p, bytes);
        used += bytes;
        visible += (size_t)width;
        p += bytes;
    }
    if (colored && used + 4 < cap) { memcpy(out + used, "\033[0m", 4); used += 4; }
    while (visible < columns - 2 && used < cap - 5) { out[used++] = ' '; visible++; }
    if (force_ascii) out[used++] = '|';
    else if (used + 3 < cap) { out[used++] = (char)0xe2; out[used++] = (char)0x94; out[used++] = (char)0x82; }
    out[used] = '\0';
}

static void classify_region(Region *region)
{
    const char *path = region->path;
    if (strstr(path, "[heap]")) strcpy(region->segment, "HEAP");
    else if (strstr(path, "[stack")) strcpy(region->segment, "STACK");
    else if (strstr(path, "[vdso]") || strstr(path, "[vvar]")) strcpy(region->segment, "VDSO/VVAR");
    else if (strstr(path, ".so") || strstr(path, ".so.")) strcpy(region->segment, "SHARED LIB");
    else if (region->perms[2] == 'x') strcpy(region->segment, "TEXT/CODE");
    else if (path[0] == '/') strcpy(region->segment, "DATA/BSS");
    else strcpy(region->segment, "ANON/MMAP");
}

static void snapshot_free(Snapshot *snap)
{
    free(snap->items);
    memset(snap, 0, sizeof(*snap));
}

static int snapshot_copy(Snapshot *destination, const Snapshot *source)
{
    *destination = *source;
    destination->items = NULL;
    if (source->count == 0) return 0;
    destination->items = malloc(source->count * sizeof(*destination->items));
    if (!destination->items) {
        memset(destination, 0, sizeof(*destination));
        return -1;
    }
    memcpy(destination->items, source->items, source->count * sizeof(*destination->items));
    return 0;
}

static int read_snapshot(pid_t pid, Snapshot *snap)
{
    char file_path[64];
    char line[2048];
    FILE *file;
    size_t capacity = 0;
    // age check kori pid er proc files readable kina
    snprintf(file_path, sizeof(file_path), "/proc/%ld/comm", (long)pid);
    file = fopen(file_path, "r");
    if (file) {
        if (fgets(snap->name, sizeof(snap->name), file)) snap->name[strcspn(snap->name, "\n")] = '\0';
        fclose(file);
    } else {
        snprintf(snap->name, sizeof(snap->name), "unknown");
    }
    snprintf(file_path, sizeof(file_path), "/proc/%ld/status", (long)pid);
    file = fopen(file_path, "r");
    if (!file) return -1;
    while (fgets(line, sizeof(line), file)) {
        if (sscanf(line, "State: %31[^\n]", snap->state) == 1) continue;
        if (sscanf(line, "VmSize: %lu kB", &snap->vm_size_kb) == 1) continue;
        (void)sscanf(line, "VmRSS: %lu kB", &snap->vm_rss_kb);
    }
    fclose(file);
    snprintf(file_path, sizeof(file_path), "/proc/%ld/stat", (long)pid);
    file = fopen(file_path, "r");
    if (file) {
        char *right;
        unsigned int field = 3;
        // comm er moddhe space thakleo last bracket theke field count thik thake
        if (fgets(line, sizeof(line), file) && (right = strrchr(line, ')')) != NULL) {
            char *token = strtok(right + 1, " \t\n");
            while (token) {
                if (field == 10) snap->minflt = strtoul(token, NULL, 10);
                if (field == 12) snap->majflt = strtoul(token, NULL, 10);
                field++;
                token = strtok(NULL, " \t\n");
            }
        }
        fclose(file);
    }
    snprintf(file_path, sizeof(file_path), "/proc/%ld/maps", (long)pid);
    file = fopen(file_path, "r");
    if (!file) return -1;
    while (fgets(line, sizeof(line), file) && snap->count < REGION_LIMIT) {
        Region region;
        int path_offset = 0;
        memset(&region, 0, sizeof(region));
        if (sscanf(line, "%lx-%lx %4s %lx %*s %*s %n", &region.start, &region.end,
                   region.perms, &region.offset, &path_offset) < 4) continue;
        region.size = region.end - region.start;
        if (path_offset > 0) {
            char *path = line + path_offset;
            path[strcspn(path, "\n")] = '\0';
            while (*path == ' ') path++;
            snprintf(region.path, sizeof(region.path), "%s", *path ? path : "[anonymous]");
        } else strcpy(region.path, "[anonymous]");
        classify_region(&region);
        if (snap->count == capacity) {
            size_t next = capacity ? capacity * 2 : 128;
            Region *grown = realloc(snap->items, next * sizeof(*grown));
            if (!grown) { fclose(file); return -1; }
            snap->items = grown;
            capacity = next;
        }
        snap->items[snap->count++] = region;
    }
    fclose(file);
    // gap gula count kortesi virtual memory er adjacent mapping gula diye
    for (size_t i = 0; i + 1 < snap->count; i++) {
        if (snap->items[i + 1].start > snap->items[i].end && snap->items[i + 1].start < 0x800000000000UL)
            snap->gaps += snap->items[i + 1].start - snap->items[i].end;
    }
    return 0;
}

static int same_region(const Region *a, const Region *b)
{
    return a->start == b->start && strcmp(a->path, b->path) == 0;
}

static void add_ghost(const Region *region)
{
    if (ghost_count == REGION_LIMIT) {
        memmove(ghosts, ghosts + 1, (REGION_LIMIT - 1) * sizeof(*ghosts));
        ghost_count--;
    }
    Ghost *ghost = &ghosts[ghost_count++];
    ghost->start = region->start;
    ghost->end = region->end;
    ghost->delta = -(long)region->size;
    ghost->ticks = GHOST_TICKS;
    snprintf(ghost->path, sizeof(ghost->path), "%s", region->path);
    snprintf(ghost->segment, sizeof(ghost->segment), "%s", region->segment);
}

static void compare_snapshots(Snapshot *previous, Snapshot *current)
{
    for (size_t i = 0; i < previous->count; i++) {
        Region *old = &previous->items[i];
        int found = 0;
        for (size_t j = 0; j < current->count; j++) {
            Region *now = &current->items[j];
            if (!same_region(old, now)) continue;
            found = 1;
            if (old->size != now->size) {
                now->delta = (long)now->size - (long)old->size;
                snprintf(now->diff, sizeof(now->diff), "%s", now->delta > 0 ? "+GROW" : "-SHRINK");
                if (now->delta > 0) allocated_total += (unsigned long long)now->delta;
                else freed_total += (unsigned long long)(-now->delta);
            }
            if (strcmp(old->perms, now->perms) != 0) snprintf(now->diff, sizeof(now->diff), "~PERM");
            break;
        }
        if (!found) {
            add_ghost(old);
            freed_total += old->size;
        }
    }
    for (size_t j = 0; j < current->count; j++) {
        int found = 0;
        for (size_t i = 0; i < previous->count; i++) if (same_region(&previous->items[i], &current->items[j])) { found = 1; break; }
        if (!found) {
            snprintf(current->items[j].diff, sizeof(current->items[j].diff), "+NEW");
            current->items[j].delta = (long)current->items[j].size;
            allocated_total += current->items[j].size;
        }
    }
}

static void format_size(unsigned long long bytes, char *out, size_t cap)
{
    if (bytes >= 1024ULL * 1024ULL * 1024ULL) snprintf(out, cap, "%.1fG", (double)bytes / (1024.0 * 1024.0 * 1024.0));
    else if (bytes >= 1024ULL * 1024ULL) snprintf(out, cap, "%.1fM", (double)bytes / (1024.0 * 1024.0));
    else if (bytes >= 1024ULL) snprintf(out, cap, "%.1fK", (double)bytes / 1024.0);
    else snprintf(out, cap, "%lluB", bytes);
}

static void print_once(pid_t pid)
{
    Snapshot snap = {0};
    unsigned long long segment_bytes[7] = {0};
    size_t segment_counts[7] = {0};
    unsigned long long mapped_bytes = 0;
    if (read_snapshot(pid, &snap) != 0) {
        fprintf(stderr, "memlens: cannot read process %ld: %s\n", (long)pid, strerror(errno));
        snapshot_free(&snap);
        exit(1);
    }
    printf("MemLens: Process Memory Snapshot\nPID: %ld  Name: %s  State: %s\n", (long)pid, snap.name, snap.state);
    printf("VmSize: %lu kB  VmRSS: %lu kB (%lu physical pages)\n", snap.vm_size_kb, snap.vm_rss_kb,
           snap.vm_rss_kb / (unsigned long)(sysconf(_SC_PAGESIZE) / 1024));
    printf("MinFlt: %lu  MajFlt: %lu  Regions: %zu  Virtual Gaps: %llu bytes  Page: 4KB\n",
           snap.minflt, snap.majflt, snap.count, snap.gaps);
    for (size_t i = 0; i < snap.count; i++) {
        mapped_bytes += snap.items[i].size;
        for (size_t j = 0; j < 7; j++) if (strcmp(snap.items[i].segment, segment_names[j]) == 0) {
            segment_bytes[j] += snap.items[i].size;
            segment_counts[j]++;
            break;
        }
    }
    puts("Segment totals: bytes, mapped-space share, and region count");
        // seperate mapping gulor byte total eikhane group kortesi
    for (size_t i = 0; i < 7; i++) if (segment_counts[i]) {
        printf("%-10s %10llu bytes  %5.1f%%  %zu regions\n", segment_names[i], segment_bytes[i],
            mapped_bytes ? 100.0 * (double)segment_bytes[i] / (double)mapped_bytes : 0.0, segment_counts[i]);
    }
    puts("\nADDRESS RANGE                 SIZE       PERM  SEGMENT    MAPPING / PATH");
    for (size_t i = 0; i < snap.count; i++) {
        Region *r = &snap.items[i];
        char size_text[32];
        format_size(r->size, size_text, sizeof(size_text));
        printf("%016lx-%016lx  %-9s %-4s  %-10s %s\n", r->start, r->end, size_text, r->perms, r->segment, r->path);
    }
    snapshot_free(&snap);
}

typedef struct { pid_t pid; uid_t uid; unsigned long rss; char name[128]; } ProcessEntry;

static int process_compare(const void *left, const void *right)
{
    const ProcessEntry *a = left, *b = right;
    if (a->uid != b->uid) return a->uid == getuid() ? -1 : 1;
    if (a->rss != b->rss) return a->rss < b->rss ? 1 : -1;
    return a->pid < b->pid ? -1 : 1;
}

static int region_size_compare(const void *left, const void *right)
{
    const Region *a = left, *b = right;
    if (a->size != b->size) return a->size < b->size ? 1 : -1;
    return a->start < b->start ? -1 : 1;
}

static int collect_processes(ProcessEntry **result, size_t *count, int all_users)
{
    DIR *proc = opendir("/proc");
    struct dirent *entry;
    ProcessEntry *items = NULL;
    size_t used = 0, capacity = 0;
    if (!proc) return -1;
    while ((entry = readdir(proc)) != NULL) {
        char *end = NULL;
        long value = strtol(entry->d_name, &end, 10);
        char path[96], line[512];
        FILE *file;
        ProcessEntry item;
        int have_uid = 0;
        if (!end || *end || value <= 0) continue;
        memset(&item, 0, sizeof(item));
        item.pid = (pid_t)value;
        snprintf(path, sizeof(path), "/proc/%ld/status", value);
        file = fopen(path, "r");
        if (!file) continue;
        while (fgets(line, sizeof(line), file)) {
            unsigned int uid;
            if (sscanf(line, "Uid: %u", &uid) == 1) { item.uid = (uid_t)uid; have_uid = 1; }
            if (sscanf(line, "VmRSS: %lu kB", &item.rss) == 1) continue;
            if (sscanf(line, "Name: %127[^\n]", item.name) == 1) continue;
        }
        fclose(file);
        if (!have_uid || (!all_users && item.uid != getuid())) continue;
        if (used == capacity) {
            size_t next = capacity ? capacity * 2 : 64;
            ProcessEntry *grown = realloc(items, next * sizeof(*grown));
            if (!grown) { free(items); closedir(proc); return -1; }
            items = grown;
            capacity = next;
        }
        items[used++] = item;
    }
    closedir(proc);
    qsort(items, used, sizeof(*items), process_compare);
    *result = items;
    *count = used;
    return 0;
}

static pid_t pick_process(void)
{
    int all_users = 0;
    char input[64];
    for (;;) {
        ProcessEntry *items = NULL;
        size_t count = 0;
        if (collect_processes(&items, &count, all_users) != 0) return -1;
        printf("\033[2J\033[HMemLens Process Picker  [u] toggle all users  [number] attach  [q] quit\n\n");
        printf(" %-7s %-9s %-9s %s\n", "PID", "UID", "VmRSS", "PROCESS");
        size_t limit = count < 30 ? count : 30;
        for (size_t i = 0; i < limit; i++) printf(" %-7ld %-9u %-9lu %s\n", (long)items[i].pid,
            (unsigned int)items[i].uid, items[i].rss, items[i].name);
        printf("\nPID, u, or q > ");
        fflush(stdout);
        if (!fgets(input, sizeof(input), stdin)) { free(items); return -1; }
        if (input[0] == 'q' || input[0] == 'Q') { free(items); return -1; }
        if (input[0] == 'u' || input[0] == 'U') { all_users = !all_users; free(items); continue; }
        char *end = NULL;
        long pid = strtol(input, &end, 10);
        free(items);
        if (end != input && pid > 0) return (pid_t)pid;
    }
}

static void append_text(char *buffer, size_t cap, size_t *used, const char *text)
{
    if (*used < cap) {
        int n = snprintf(buffer + *used, cap - *used, "%s", text);
        if (n > 0) *used += (size_t)n < cap - *used ? (size_t)n : cap - *used - 1;
    }
}

static void append_line(char *buffer, size_t cap, size_t *used, const char *text, int width)
{
    char line[2048];
    char output[4096];
    (void)utf8_display_width(text);
    if (width > (int)sizeof(line) - 1) width = (int)sizeof(line) - 1;
    draw_box_line(line, sizeof(line), text, (size_t)width);
    snprintf(output, sizeof(output), "%s\033[K\r\n", line);
    append_text(buffer, cap, used, output);
}

static const char *graph_char(unsigned int level)
{
    static const char *braille[] = {"⠀", "⣀", "⣤", "⣶", "⣿"};
    static const char ascii[] = " .:#";
    if (force_ascii) return level > 3 ? "#" : (char[2]){ascii[level], '\0'};
    return braille[level > 4 ? 4 : level];
}

static const char *change_label(const Region *region, char *out, size_t cap)
{
    if (strcmp(region->diff, "+NEW") == 0) snprintf(out, cap, "New +%ldB", region->delta);
    else if (strcmp(region->diff, "-FREED") == 0) snprintf(out, cap, "Freed %ldB", region->delta);
    else if (strcmp(region->diff, "+GROW") == 0) snprintf(out, cap, "Grew +%ldB", region->delta);
    else if (strcmp(region->diff, "-SHRINK") == 0) snprintf(out, cap, "Shrank %ldB", region->delta);
    else if (strcmp(region->diff, "~PERM") == 0) snprintf(out, cap, "Access changed");
    else if (cap > 0) out[0] = '\0';
    return out;
}

static void render_frame(pid_t pid, Snapshot *snap, int width, int height)
{
    char frame[FRAME_LIMIT], line[2048], size_text[32], freed_text[32];
    Region *sorted_items = NULL;
    Region *table_items = snap->items;
    size_t used = 0;
    const int inner = width > 2 ? width : 3;
    frame[0] = '\0';
    append_text(frame, sizeof(frame), &used, "\033[H");
    if (sort_by_size && snap->count) {
        sorted_items = malloc(snap->count * sizeof(*sorted_items));
        if (sorted_items) {
            memcpy(sorted_items, snap->items, snap->count * sizeof(*sorted_items));
            qsort(sorted_items, snap->count, sizeof(*sorted_items), region_size_compare);
            table_items = sorted_items;
        }
    }
    snprintf(line, sizeof(line), " MemLens | PID %ld %s | %s | %s | order: %s ",
        (long)pid, snap->name, snap->state, paused ? "PAUSED" : "LIVE",
        sort_by_size ? "largest first" : "address");
    append_line(frame, sizeof(frame), &used, line, inner);
    snprintf(line, sizeof(line), " Memory: virtual %lu kB | in RAM %lu kB (%lu pages) ", snap->vm_size_kb,
        snap->vm_rss_kb, snap->vm_rss_kb / (unsigned long)(sysconf(_SC_PAGESIZE) / 1024));
    append_line(frame, sizeof(frame), &used, line, inner);
    snprintf(line, sizeof(line), " Page faults: minor %lu (no disk I/O) | major %lu (disk I/O) ", snap->minflt, snap->majflt);
    append_line(frame, sizeof(frame), &used, line, inner);
    format_size(freed_total - baseline_freed, freed_text, sizeof(freed_text));
    snprintf(line, sizeof(line), " Mapped since reset: %s added | %s freed ",
        (format_size(allocated_total - baseline_allocated, size_text, sizeof(size_text)), size_text),
        freed_text);
    append_line(frame, sizeof(frame), &used, line, inner);
    append_line(frame, sizeof(frame), &used, " RAM history: recent samples; taller bars mean more resident memory ", inner);
    unsigned long long maximum = 1;
    for (size_t i = 0; i < GRAPH_SIZE; i++) if (rss_history[i] > maximum) maximum = rss_history[i];
    for (int row = 3; row >= 0; row--) {
        size_t pos = history_pos;
        line[0] = '\0';
        size_t at = 0;
        for (int col = 0; col < 60 && at + 8 < sizeof(line); col++) {
            size_t index = (pos + (size_t)col) % GRAPH_SIZE;
            unsigned int level = (unsigned int)((rss_history[index] * 4 / maximum));
            if (level > 4) level = 4;
            if ((int)level >= row) {
                const char *symbol = graph_char(level);
                at += (size_t)snprintf(line + at, sizeof(line) - at, "%s", symbol);
            } else line[at++] = ' ';
        }
        line[at] = '\0';
        append_line(frame, sizeof(frame), &used, line, inner);
    }
    append_line(frame, sizeof(frame), &used, " MAPPED MEMORY MAP: each letter shows a type of mapped region ", inner);
    unsigned long long totals[7] = {0};
    size_t counts[7] = {0};
    unsigned long long mapped_bytes = 0;
    for (size_t i = 0; i < snap->count; i++) {
        mapped_bytes += snap->items[i].size;
        for (size_t j = 0; j < 7; j++) if (strcmp(snap->items[i].segment, segment_names[j]) == 0) {
            totals[j] += snap->items[i].size;
            counts[j]++;
            break;
        }
    }
    line[0] = '\0';
    size_t line_at = (size_t)snprintf(line, sizeof(line), " MAP | ");
    size_t map_columns = inner > 9 ? (size_t)(inner - 9) : 1;
    snprintf(line, sizeof(line), " MAP | ");
    line_at = strlen(line);
    size_t map_used = 0;
    for (size_t i = 0; i < snap->count && map_used < map_columns && line_at + 1 < sizeof(line); i++) {
        size_t share = mapped_bytes ? (size_t)((double)snap->items[i].size * (double)map_columns / (double)mapped_bytes) : 1;
        char code = '?';
        for (size_t j = 0; j < 7; j++) if (strcmp(snap->items[i].segment, segment_names[j]) == 0) { code = segment_codes[j]; break; }
        if (share == 0) share = 1;
        while (share-- && map_used < map_columns && line_at + 1 < sizeof(line)) { line[line_at++] = code; map_used++; }
    }
    line[line_at] = '\0';
    append_line(frame, sizeof(frame), &used, line, inner);
    snprintf(line, sizeof(line), " Map key: T code, D data, H heap, A anonymous, L libraries, S stack, V kernel ");
    append_line(frame, sizeof(frame), &used, line, inner);
    snprintf(line, sizeof(line), " Unmapped virtual gaps: %llu bytes | Page size: %ld bytes ", snap->gaps, sysconf(_SC_PAGESIZE));
    append_line(frame, sizeof(frame), &used, line, inner);
    append_line(frame, sizeof(frame), &used, " SEL CHANGE           ADDRESS RANGE          SIZE    ACCESS TYPE     MAPPING ", inner);
    int table_rows = height - 19;
    if (table_rows < 1) table_rows = 1;
    size_t visible = 0;
    int has_ghost = 0;
    for (size_t i = 0; i < ghost_count; i++) if (ghosts[i].ticks > 0) { has_ghost = 1; break; }
    size_t active_rows = (size_t)table_rows - (has_ghost && table_rows > 1 ? 1U : 0U);
    if (scroll_offset > snap->count) scroll_offset = snap->count;
    for (size_t i = scroll_offset; i < snap->count && visible < active_rows; i++, visible++) {
        Region *r = &table_items[i];
        char diff_text[48];
        const char *permission_color = r->perms[2] == 'x' ? "\033[31m" : (r->perms[1] == 'w' ? "\033[33m" : "\033[32m");
        format_size(r->size, size_text, sizeof(size_text));
        if (show_diffs) (void)change_label(r, diff_text, sizeof(diff_text));
        else diff_text[0] = '\0';
        snprintf(line, sizeof(line), " %c %-16.16s %lx-%lx %-7s %s%-4s\033[0m %-8.8s %s",
            i == selected_region % (snap->count ? snap->count : 1) ? '>' : ' ', diff_text,
            r->start, r->end, size_text, permission_color, r->perms, r->segment, r->path);
        append_line(frame, sizeof(frame), &used, line, inner);
    }
    for (size_t i = ghost_count; i > 0 && visible < (size_t)table_rows; i--) {
        Ghost *g = &ghosts[i - 1];
        if (g->ticks <= 0) continue;
        format_size((unsigned long long)(-g->delta), size_text, sizeof(size_text));
        snprintf(line, sizeof(line), "   %-16s %lx-%lx %-7s      %-8.8s %s", "Freed mapping", g->start, g->end,
            size_text, g->segment, g->path);
        append_line(frame, sizeof(frame), &used, line, inner);
        visible++;
    }
    while (visible++ < (size_t)table_rows) append_line(frame, sizeof(frame), &used, "", inner);
    Region *selected = snap->count ? &table_items[selected_region % snap->count] : NULL;
    if (selected) {
        unsigned long previous_end = 0;
        for (size_t i = 0; i < snap->count; i++) if (snap->items[i].end <= selected->start && snap->items[i].end > previous_end) previous_end = snap->items[i].end;
        unsigned long long prev_gap = previous_end ? selected->start - previous_end : 0;
        snprintf(line, sizeof(line), " Selected range: %lx-%lx | offset %lx | pages %lu | gap before %llu bytes ",
            selected->start, selected->end, selected->offset, selected->size / (unsigned long)sysconf(_SC_PAGESIZE), prev_gap);
        append_line(frame, sizeof(frame), &used, line, inner);
        snprintf(line, sizeof(line), " Access %s: r=read w=write x=execute | %s ", selected->perms, selected->segment);
    } else snprintf(line, sizeof(line), " Process exited: press p to choose another process ");
    append_line(frame, sizeof(frame), &used, line, inner);
    snprintf(line, sizeof(line), " q quit | p pick PID | Space pause | j/k select | a ASCII %s ",
        force_ascii ? "ON" : "OFF");
    append_line(frame, sizeof(frame), &used, line, inner);
    snprintf(line, sizeof(line), " s sort %s | f changes %s | b reset totals ",
        sort_by_size ? "by size" : "by address", show_diffs ? "shown" : "hidden");
    append_line(frame, sizeof(frame), &used, line, inner);
    (void)write(STDOUT_FILENO, frame, used);
    if (!paused) for (size_t i = 0; i < ghost_count; i++) if (ghosts[i].ticks > 0) ghosts[i].ticks--;
    free(sorted_items);
}

static int terminal_start(void)
{
    struct termios raw;
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) return -1;
    if (tcgetattr(STDIN_FILENO, &saved_termios) != 0) return -1;
    raw = saved_termios;
    raw.c_lflag &= (tcflag_t)~(ECHO | ICANON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw) != 0) return -1;
    terminal_active = 1;
    (void)write(STDOUT_FILENO, "\033[?1049h\033[?25l", sizeof("\033[?1049h\033[?25l") - 1);
    return 0;
}

static pid_t launch_demo(void)
{
    const char *candidates[] = {"./memlens-churn", "./churn", NULL};
    char local_path[PATH_LIMIT];
    snprintf(local_path, sizeof(local_path), "%s/.local/bin/memlens-churn", getenv("HOME") ? getenv("HOME") : "");
    pid_t child = fork();
    if (child != 0) return child;
    for (size_t i = 0; i < 3; i++) {
        const char *path = i < 2 ? candidates[i] : local_path;
        if (access(path, X_OK) == 0) {
            execl(path, path, "--quiet", (char *)NULL);
            break;
        }
    }
    _exit(127);
}

static int run_tui(pid_t pid, pid_t demo_child)
{
    Snapshot baseline = {0};
    Snapshot previous = {0};
    Snapshot current = {0};
    int alive = 1;
    if (terminal_start() != 0) {
        fprintf(stderr, "memlens: interactive mode requires a terminal; use --once <pid> for a snapshot\n");
        if (demo_child > 0) {
            (void)kill(demo_child, SIGTERM);
            while (waitpid(demo_child, NULL, 0) < 0 && errno == EINTR) { }
        }
        return 1;
    }
    atexit(restore_terminal);
    (void)signal(SIGINT, signal_handler);
    (void)signal(SIGTERM, signal_handler);
    (void)signal(SIGWINCH, signal_handler);
    while (!stop_requested) {
        struct winsize ws;
        int width = 80, height = 24;
        char key;
        if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0) {
            if (ws.ws_col >= 80) width = ws.ws_col > 240 ? 240 : ws.ws_col;
            if (ws.ws_row >= 24) height = ws.ws_row > 100 ? 100 : ws.ws_row;
        }
        resize_pending = 0;
        if (!paused && read_snapshot(pid, &current) == 0) {
            alive = 1;
            if (!baseline.items) (void)snapshot_copy(&baseline, &current);
            if (previous.items) compare_snapshots(&previous, &current);
            rss_history[history_pos] = current.vm_rss_kb;
            history_pos = (history_pos + 1) % GRAPH_SIZE;
            if (selected_region >= current.count && current.count) selected_region = current.count - 1;
            render_frame(pid, &current, width, height);
            snapshot_free(&previous);
            previous = current;
            memset(&current, 0, sizeof(current));
        } else if (paused && previous.items) {
            render_frame(pid, &previous, width, height);
        } else if (!paused && errno == EACCES) {
            (void)write(STDOUT_FILENO, "\033[H[PROCESS UNREADABLE - /proc permission denied]\033[K",
                sizeof("\033[H[PROCESS UNREADABLE - /proc permission denied]\033[K") - 1);
        } else if (!paused && (!alive || (kill(pid, 0) != 0 && errno == ESRCH))) {
            alive = 0;
            (void)write(STDOUT_FILENO, "\033[2J\033[H[PROCESS EXITED - Press p to pick new PID]\r\n[q] Quit\r\n",
                sizeof("\033[2J\033[H[PROCESS EXITED - Press p to pick new PID]\r\n[q] Quit\r\n") - 1);
        }
        if (read(STDIN_FILENO, &key, 1) == 1) {
            if (key == 'q') break;
            if (key == 'a') force_ascii = !force_ascii;
            if (key == 'f') show_diffs = !show_diffs;
            if (key == 'b') {
                Snapshot *source = previous.items ? &previous : &current;
                snapshot_free(&baseline);
                (void)snapshot_copy(&baseline, source);
                baseline_allocated = allocated_total;
                baseline_freed = freed_total;
            }
            if (key == ' ') paused = !paused;
            if (key == 'j' && selected_region + 1 < previous.count) selected_region++;
            if (key == 'k' && selected_region > 0) selected_region--;
            if (key == 'j' || key == 'k') {
                size_t page_rows = height > 19 ? (size_t)(height - 19) : 1;
                if (selected_region < scroll_offset) scroll_offset = selected_region;
                else if (selected_region >= scroll_offset + page_rows) scroll_offset = selected_region - page_rows + 1;
            }
            if (key == 's') { sort_by_size = !sort_by_size; selected_region = 0; scroll_offset = 0; }
            if (key == 'p') {
                restore_terminal();
                pid = pick_process();
                if (pid <= 0) break;
                if (terminal_start() != 0) break;
                snapshot_free(&baseline);
                snapshot_free(&previous);
                allocated_total = 0;
                freed_total = 0;
                baseline_allocated = 0;
                baseline_freed = 0;
                alive = 1;
            }
        }
        struct timespec delay = {0, 500000000L};
        (void)nanosleep(&delay, NULL);
    }
    snapshot_free(&previous);
    snapshot_free(&current);
    snapshot_free(&baseline);
    restore_terminal();
    if (demo_child > 0) {
        (void)kill(demo_child, SIGTERM);
        while (waitpid(demo_child, NULL, 0) < 0 && errno == EINTR) { }
    }
    return 0;
}

static void usage(FILE *out)
{
    fputs("MemLens: Process Memory Topography Visualizer\n"
          "Usage: memlens [pid] | --demo | --once <pid> | --ascii | --help\n"
          "With no arguments, opens the process picker.\n", out);
}

int main(int argc, char **argv)
{
    pid_t pid = -1;
    pid_t demo_child = -1;
    if (argc > 1 && strcmp(argv[1], "--help") == 0) { usage(stdout); return 0; }
    if (argc > 1 && strcmp(argv[1], "--ascii") == 0) { force_ascii = 1; argc--; argv++; }
    if (argc > 1 && strcmp(argv[1], "--once") == 0) {
        if (argc < 3) { usage(stderr); return 2; }
        char *end = NULL;
        long value = strtol(argv[2], &end, 10);
        if (!end || *end || value <= 0) { fputs("memlens: PID must be a positive integer\n", stderr); return 2; }
        print_once((pid_t)value);
        return 0;
    }
    if (argc > 1 && strcmp(argv[1], "--demo") == 0) {
        demo_child = launch_demo();
        if (demo_child < 0) { perror("memlens: fork"); return 1; }
        struct timespec delay = {0, 100000000L};
        (void)nanosleep(&delay, NULL);
        pid = demo_child;
    } else if (argc > 1) {
        char *end = NULL;
        long value = strtol(argv[1], &end, 10);
        if (!end || *end || value <= 0) { usage(stderr); return 2; }
        pid = (pid_t)value;
    } else pid = pick_process();
    if (pid <= 0) return 0;
    return run_tui(pid, demo_child);
}