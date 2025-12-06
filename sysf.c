/*
 * Simulated OS Kernel in C (v1.7 - Cross-Platform)
 *
 * --- FEATURES ---
 * 1. HYBRID FILE SYSTEM: `echo` and `mkdir` create REAL files/folders.
 * 2. Hierarchical VFS: `cd`, `ls`, `mkdir` for the virtual file system.
 * 3. LRU Page Replacement: `memdump` shows LRU timestamps.
 * 4. Schedulers: Round Robin (`rr`) and `priority`.
 * 5. `runsim` command with Gantt chart (100-tick limit).
 * 6. "Infinite" burst time (`run ... inf`).
 * 7. System call layer.
 *
 * --- (v1.7) FIXES ---
 * - Made `mkdir` cross-platform (works on Windows/MinGW and Linux/WSL).
 *
 * Compile (Linux/WSL): gcc -o sim_os_lru sys_fixed.c -Wall
 * Compile (Windows):   gcc -o sim_os_lru.exe sys_fixed.c -Wall
 * Run:     ./sim_os_lru
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h> // For real mkdir() on Linux/WSL

#ifdef _WIN32
#include <direct.h>   // For real _mkdir() on Windows
#endif

// --- System-Wide Constants ---
#define RAM_SIZE 640         // 1024 "bytes" of memory
#define PAGE_SIZE 64          // bytes per frame/page
#define NUM_FRAMES (RAM_SIZE / PAGE_SIZE) // 16 frames
#define MAX_VFS_NODES 50      // Max files + directories
#define MAX_PROCESSES 10      // Max processes in the system
#define TIME_QUANTUM 4        // Time slice for Round Robin
#define MAX_COMMAND_LEN 256
#define MAX_FILE_CONTENT 512
#define RUNSIM_MAX_TICKS 100  // Max ticks for Gantt chart
#define MAX_CHILDREN_PER_DIR 10 // Max files/dirs in a single dir

// --- 0. Core Data Structures (Defined early to prevent errors) ---

typedef struct {
    int owner_pid;        // which PID owns this frame, -1 if free
    int owner_page;       // which virtual page number inside owner process
    unsigned long last_used; // monotonic counter for LRU
    char data[PAGE_SIZE]; // simulated page contents (optional)
} Frame;

typedef enum { NEW, READY, RUNNING, TERMINATED } ProcessState;

// --- VFS Node Structure ---
typedef enum { NODE_FILE, NODE_DIR } NodeType;

typedef struct VFSNode {
    char name[100];
    NodeType type;
    int in_use;

    // Pointers for tree structure
    struct VFSNode* parent;
    struct VFSNode* children[MAX_CHILDREN_PER_DIR];
    int child_count;

    // File content (if type == NODE_FILE)
    char content[MAX_FILE_CONTENT];
} VFSNode;


typedef struct PCB {
    int pid;
    char name[100];
    ProcessState state;
    int priority;
    int mem_addr; // display: first frame index * PAGE_SIZE
    int mem_size;
    int requested_runtime;  // Total time requested. -1 for infinite.
    int total_runtime;
    int rr_quantum_left;

    /* paging */
    int *page_table; // maps virtual page -> physical frame index, -1 if swapped
    int num_pages;
} PCB;

// --- Global Variables ---
Frame physical_frames[NUM_FRAMES];
unsigned long lru_counter = 1; // increments on accesses
int kernel_uptime = 0;
int next_pid = 1; // Start PIDs from 1
PCB process_table[MAX_PROCESSES]; // Define the global process table
int current_running_pid = -1; // -1 = IDLE

// --- VFS Globals ---
VFSNode vfs_nodes[MAX_VFS_NODES]; // Our "disk"
int vfs_node_count = 0;
VFSNode* vfs_root = NULL;
VFSNode* current_directory = NULL;


// --- 1. Memory Manager (paging + LRU) ---

void init_frames() {
    for (int i = 0; i < NUM_FRAMES; i++) {
        physical_frames[i].owner_pid = -1;
        physical_frames[i].owner_page = -1;
        physical_frames[i].last_used = 0;
        memset(physical_frames[i].data, 0, PAGE_SIZE);
    }
}

int count_free_frames() {
    int cnt = 0;
    for (int i = 0; i < NUM_FRAMES; i++) if (physical_frames[i].owner_pid == -1) cnt++;
    return cnt;
}

int evict_lru_frame() {
    int victim = -1;
    unsigned long min_ts = (unsigned long)-1;
    for (int i = 0; i < NUM_FRAMES; i++) {
        if (physical_frames[i].owner_pid != -1) {
            if (physical_frames[i].last_used < min_ts) {
                min_ts = physical_frames[i].last_used;
                victim = i;
            }
        }
    }
    if (victim == -1) return -1;

    int pid = physical_frames[victim].owner_pid;
    int page = physical_frames[victim].owner_page;
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid) {
            if (process_table[i].page_table && page >= 0 && page < process_table[i].num_pages) {
                process_table[i].page_table[page] = -1; // swapped out
            }
            break;
        }
    }

    physical_frames[victim].owner_pid = -1;
    physical_frames[victim].owner_page = -1;
    physical_frames[victim].last_used = 0;
    memset(physical_frames[victim].data, 0, PAGE_SIZE);
    return victim;
}

int mem_allocate(int size, int pid) {
    int pages_needed = (size + PAGE_SIZE - 1) / PAGE_SIZE;

    int pidx = -1;
    for (int i = 0; i < MAX_PROCESSES; i++) if (process_table[i].pid == pid) { pidx = i; break; }
    if (pidx == -1) return -1;

    process_table[pidx].num_pages = pages_needed;
    process_table[pidx].page_table = (int*)malloc(sizeof(int) * pages_needed);
    if (!process_table[pidx].page_table) return -1;
    for (int i = 0; i < pages_needed; i++) process_table[pidx].page_table[i] = -1;

    while (count_free_frames() < pages_needed) {
        int v = evict_lru_frame();
        if (v == -1) return -1;
    }

    int assigned = 0;
    for (int f = 0; f < NUM_FRAMES && assigned < pages_needed; f++) {
        if (physical_frames[f].owner_pid == -1) {
            physical_frames[f].owner_pid = pid;
            physical_frames[f].owner_page = assigned;
            physical_frames[f].last_used = lru_counter++;
            process_table[pidx].page_table[assigned] = f;
            assigned++;
        }
    }

    if (assigned != pages_needed) return -1;
    return physical_frames[ process_table[pidx].page_table[0] ].owner_pid == pid ? process_table[pidx].page_table[0] * PAGE_SIZE : -1;
}

void mem_free(int pid) {
    for (int f = 0; f < NUM_FRAMES; f++) {
        if (physical_frames[f].owner_pid == pid) {
            physical_frames[f].owner_pid = -1;
            physical_frames[f].owner_page = -1;
            physical_frames[f].last_used = 0;
            memset(physical_frames[f].data, 0, PAGE_SIZE);
        }
    }
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].pid == pid) {
            if (process_table[i].page_table) {
                free(process_table[i].page_table);
                process_table[i].page_table = NULL;
                process_table[i].num_pages = 0;
            }
            break;
        }
    }
}

void mem_dump() {
    printf("--- Physical Frames (frame_index: owner_pid:owner_page @ last_used) ---\n");
    for (int i = 0; i < NUM_FRAMES; i++) {
        if (physical_frames[i].owner_pid == -1) printf("[%02d] FREE\n", i);
        else printf("[%02d] PID %d : page %d @ %lu\n", i, physical_frames[i].owner_pid, physical_frames[i].owner_page, physical_frames[i].last_used);
    }
    printf("-------------------------------------------------------------\n");
}

// --- 2. Hierarchical File System (NEW) ---

VFSNode* vfs_new_node(const char* name, NodeType type, VFSNode* parent) {
    if (vfs_node_count >= MAX_VFS_NODES) {
        return NULL;
    }
    VFSNode* node = &vfs_nodes[vfs_node_count++];
    node->in_use = 1;
    strncpy(node->name, name, 99);
    node->name[99] = '\0';
    node->type = type;
    node->parent = parent;
    node->child_count = 0;
    if (type == NODE_FILE) {
        memset(node->content, 0, MAX_FILE_CONTENT);
    }
    return node;
}

void fs_init() {
    // Init all nodes
    for (int i = 0; i < MAX_VFS_NODES; i++) {
        vfs_nodes[i].in_use = 0;
    }
    vfs_node_count = 0;
    
    // Create root directory
    vfs_root = vfs_new_node("/", NODE_DIR, NULL);
    current_directory = vfs_root; // Start at root
    
    // Create /home
    VFSNode* home_dir = vfs_new_node("home", NODE_DIR, vfs_root);
    vfs_root->children[vfs_root->child_count++] = home_dir;
    
    // Create /home/welcome.txt
    VFSNode* welcome_file = vfs_new_node("welcome.txt", NODE_FILE, home_dir);
    strcpy(welcome_file->content, "Welcome to SimOS! We now have directories!");
    home_dir->children[home_dir->child_count++] = welcome_file;
}

// Find a node *within* a given parent directory
VFSNode* fs_find_node_in_dir(const char* name, VFSNode* parent) {
    for (int i = 0; i < parent->child_count; i++) {
        if (strcmp(parent->children[i]->name, name) == 0) {
            return parent->children[i];
        }
    }
    return NULL;
}

void fs_list_files() {
    printf("--- (Virtual) Contents of %s ---\n", current_directory->name);
    if (current_directory->child_count == 0) {
        printf("(empty)\n");
    }
    for (int i = 0; i < current_directory->child_count; i++) {
        VFSNode* child = current_directory->children[i];
        if (child->type == NODE_DIR) {
            printf("[DIR]  %s\n", child->name);
        } else {
            printf("[FILE] %s\n", child->name);
        }
    }
    printf("----------------------------------\n");
}

void fs_read_file(const char* filename) {
    VFSNode* node = fs_find_node_in_dir(filename, current_directory);
    if (node == NULL) {
        printf("cat: Virtual file not found: %s\n", filename);
    } else if (node->type == NODE_DIR) {
        printf("cat: '%s' is a directory.\n", filename);
    } else {
        printf("%s\n", node->content);
    }
}

// --- MODIFIED FUNCTION ---
void fs_write_file(const char* filename, const char* content) {
    VFSNode* node = fs_find_node_in_dir(filename, current_directory);
    
    if (node == NULL) { // Create new virtual file
        if (current_directory->child_count >= MAX_CHILDREN_PER_DIR) {
            printf("echo: Virtual directory '%s' is full.\n", current_directory->name);
            return;
        }
        node = vfs_new_node(filename, NODE_FILE, current_directory);
        if (node == NULL) {
            printf("echo: Virtual disk is full (max nodes reached).\n");
            return;
        }
        current_directory->children[current_directory->child_count++] = node;
    }
    
    if (node->type == NODE_DIR) {
        printf("echo: Cannot write to directory '%s'.\n", filename);
        return;
    }
    
    // 1. Write to Virtual File
    strncpy(node->content, content, MAX_FILE_CONTENT - 1);
    node->content[MAX_FILE_CONTENT - 1] = '\0';
    printf("Virtual file saved: %s\n", filename);
    
    // 2. --- NEW: Write to Real File ---
    // Note: This creates the file in the *host* directory,
    // ignoring our virtual path for simplicity.
    FILE* real_file = fopen(filename, "w");
    if (real_file == NULL) {
        printf("Error: Could not create REAL file '%s' on your laptop.\n", filename);
    } else {
        fprintf(real_file, "%s", content);
        fclose(real_file);
        printf("REAL file saved to your laptop: %s\n", filename);
    }
    // --- END NEW ---
}

// --- MODIFIED FUNCTION ---
void fs_mkdir(const char* dirname) {
    if (fs_find_node_in_dir(dirname, current_directory) != NULL) {
        printf("mkdir: Virtual '%s' already exists.\n", dirname);
        return;
    }
    if (current_directory->child_count >= MAX_CHILDREN_PER_DIR) {
        printf("mkdir: Virtual directory '%s' is full.\n", current_directory->name);
        return;
    }
    VFSNode* new_dir = vfs_new_node(dirname, NODE_DIR, current_directory);
    if (new_dir == NULL) {
        printf("mkdir: Virtual disk is full (max nodes reached).\n");
        return;
    }
    current_directory->children[current_directory->child_count++] = new_dir;
    printf("directory created: %s\n", dirname);
    
    // 2. --- NEW: Create Real Directory (Cross-Platform) ---
    int result;
    #ifdef _WIN32
        // Windows uses _mkdir and doesn't take mode
        result = _mkdir(dirname);
    #else
        // Linux/WSL uses mkdir and takes mode
        result = mkdir(dirname, 0755); // 0755 = rwxr-xr-x
    #endif

    if (result == 0) {
        printf("directory created on your laptop: %s\n", dirname);
    } else {
        // This will fail if it already exists, which is fine.
        printf("Note: Could not create directory '%s' (it might already exist).\n", dirname);
    }
    // --- END NEW ---
}

void fs_cd(const char* dirname) {
    if (strcmp(dirname, "..") == 0) {
        if (current_directory->parent != NULL) {
            current_directory = current_directory->parent;
        }
        return;
    }
    
    VFSNode* node = fs_find_node_in_dir(dirname, current_directory);
    if (node == NULL) {
        printf("cd: directory not found: %s\n", dirname);
    } else if (node->type == NODE_FILE) {
        printf("cd: '%s' is not a directory.\n", dirname);
    } else {
        current_directory = node;
    }
}

// Helper to build the path for the prompt
void get_current_path(char* buffer) {
    if (current_directory == vfs_root) {
        strcpy(buffer, "/");
        return;
    }
    
    char path_part[MAX_VFS_NODES][100];
    int depth = 0;
    VFSNode* temp = current_directory;
    
    while (temp != vfs_root) {
        strcpy(path_part[depth], temp->name);
        depth++;
        temp = temp->parent;
    }
    
    // Build the final string
    strcpy(buffer, "");
    for (int i = depth - 1; i >= 0; i--) {
        strcat(buffer, "/");
        strcat(buffer, path_part[i]);
    }
    // Handle root case
    if (depth == 0) {
        strcpy(buffer, "/");
    }
}


// --- 3. Process & Scheduler ---

int process_count = 0;

int ready_queue[MAX_PROCESSES];
int ready_queue_head = 0;
int ready_queue_tail = 0;
int ready_queue_count = 0;

typedef enum { ROUND_ROBIN, PRIORITY } SchedulerType;
SchedulerType current_scheduler = ROUND_ROBIN;

void queue_add(int pid) {
    if (ready_queue_count < MAX_PROCESSES) {
        ready_queue[ready_queue_tail] = pid;
        ready_queue_tail = (ready_queue_tail + 1) % MAX_PROCESSES;
        ready_queue_count++;
    }
}

int queue_remove() {
    if (ready_queue_count > 0) {
        int pid = ready_queue[ready_queue_head];
        ready_queue_head = (ready_queue_head + 1) % MAX_PROCESSES;
        ready_queue_count--;
        return pid;
    }
    return -1;
}

int queue_find_highest_priority() {
    if (ready_queue_count == 0) return -1;
    int best_pid = -1, best_priority = 101;
    int idx = ready_queue_head;
    for (int i = 0; i < ready_queue_count; i++) {
        int pid = ready_queue[idx];
        int pidx = -1;
        for (int j = 0; j < MAX_PROCESSES; j++) if (process_table[j].pid == pid) { pidx = j; break; }
        if (pidx != -1 && process_table[pidx].priority < best_priority) {
            best_priority = process_table[pidx].priority;
            best_pid = pid;
        }
        idx = (idx + 1) % MAX_PROCESSES;
    }
    if (best_pid == -1) return -1;
    // remove best_pid from queue
    int temp[MAX_PROCESSES], tc=0;
    while (ready_queue_count>0) { int q = queue_remove(); if (q!=best_pid) temp[tc++]=q; }
    for (int i=0;i<tc;i++) queue_add(temp[i]);
    return best_pid;
}

void proc_init() {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        process_table[i].pid = -1;
        process_table[i].state = TERMINATED;
        process_table[i].page_table = NULL;
        process_table[i].num_pages = 0;
    }
}

int get_active_process_count() {
    int c=0; for (int i=0;i<MAX_PROCESSES;i++) if (process_table[i].state!=TERMINATED) c++; return c;
}

int find_free_process_slot() {
    for (int i = 0; i < MAX_PROCESSES; i++) if (process_table[i].state == TERMINATED) return i; return -1;
}

void proc_create(const char* name, int priority, int burst_time) {
    int p_idx = find_free_process_slot();
    if (p_idx == -1) { printf("proc: Process table is full.\n"); return; }

    int pid = next_pid++;
    int mem_size = 100; // each process requests 100 bytes

    process_table[p_idx].pid = pid;
    strncpy(process_table[p_idx].name, name, 99);
    process_table[p_idx].name[99]='\0';
    process_table[p_idx].state = READY;
    process_table[p_idx].priority = priority;
    process_table[p_idx].mem_size = mem_size;
    process_table[p_idx].requested_runtime = burst_time; // Can be -1
    process_table[p_idx].total_runtime = 0;
    process_table[p_idx].rr_quantum_left = TIME_QUANTUM;
    process_table[p_idx].page_table = NULL;
    process_table[p_idx].num_pages = 0;

    int base = mem_allocate(mem_size, pid);
    process_table[p_idx].mem_addr = base;

    queue_add(pid);
    if (burst_time == -1) {
        printf("proc: Created process '%s' (PID %d, Pri %d, Time inf)\n", name, pid, priority);
    } else {
        printf("proc: Created process '%s' (PID %d, Pri %d, Time %d)\n", name, pid, priority, burst_time);
    }
}

PCB* get_process(int pid) {
    for (int i = 0; i < MAX_PROCESSES; i++) if (process_table[i].pid == pid) return &process_table[i]; return NULL;
}

void proc_kill(int pid) {
    PCB* p = get_process(pid);
    if (!p) { printf("kill: Invalid PID %d\n", pid); return; }
    if (p->state == TERMINATED) { printf("kill: Process %d already terminated.\n", pid); return; }

    mem_free(pid);
    p->state = TERMINATED;
    if (current_running_pid == pid) current_running_pid = -1;

    int temp[MAX_PROCESSES], tc=0;
    while (ready_queue_count>0) { int q = queue_remove(); if (q!=pid) temp[tc++]=q; }
    for (int i=0;i<tc;i++) queue_add(temp[i]);
    printf("proc: Killed process %d (%s)\n", pid, p->name);
}

void proc_list() {
    printf("--- Process Table ---\n");
    printf("PID Name        State       Pri Time     Mem\n");
    int found=0;
    for (int i=0;i<MAX_PROCESSES;i++) {
        if (process_table[i].state!=TERMINATED) {
            found=1;
            const char *s = (process_table[i].pid==current_running_pid)?"RUNNING":"READY";
            
            char time_str[20];
            if (process_table[i].requested_runtime == -1) {
                sprintf(time_str, "%d/inf", process_table[i].total_runtime);
            } else {
                sprintf(time_str, "%d/%d", process_table[i].total_runtime, process_table[i].requested_runtime);
            }
            
            printf("%d  %-10s   %s       %d  %-7s  %d\n",
                   process_table[i].pid, process_table[i].name, s, process_table[i].priority,
                   time_str, process_table[i].mem_addr);
        }
    }
    if (!found) printf("(No active processes)\n");
    printf("---------------------\n");
}

// --- 4. The CPU Scheduler Tick ---
void run_cpu_tick(int is_silent) {
    kernel_uptime++; 

    if (current_running_pid != -1) {
        PCB* p = get_process(current_running_pid);
        if(!p) { current_running_pid = -1; return; }

        for (int f = 0; f < NUM_FRAMES; f++) {
            if (physical_frames[f].owner_pid == p->pid) {
                physical_frames[f].last_used = lru_counter++;
            }
        }

        p->total_runtime++;
        
        if (p->requested_runtime != -1 && p->total_runtime >= p->requested_runtime) {
            if (!is_silent) printf("Process '%s' (PID %d) finished its run.\n", p->name, p->pid);
            mem_free(p->pid);
            p->state = TERMINATED;
            current_running_pid = -1;
            return;
        }

        if (current_scheduler == ROUND_ROBIN) {
            p->rr_quantum_left--;
            if (!is_silent) printf("PID %d ran. (Time slice remaining: %d)\n", current_running_pid, p->rr_quantum_left);
            if (p->rr_quantum_left == 0) {
                if (!is_silent) printf("Time slice expired for PID %d. Moving to READY.\n", current_running_pid);
                p->state = READY;
                queue_add(current_running_pid);
                current_running_pid = -1;
            }
        } else {
            if (!is_silent) printf("PID %d (Priority %d) is running.\n", current_running_pid, p->priority);
        }
    }

    if (current_running_pid == -1) {
        if (ready_queue_count == 0) {
            if (!is_silent) printf("CPU is IDLE. (Ready queue is empty)\n");
            return;
        }

        int next_pid = -1;
        if (current_scheduler == ROUND_ROBIN) next_pid = queue_remove();
        else next_pid = queue_find_highest_priority();

        if (next_pid != -1) {
            current_running_pid = next_pid;
            PCB* p = get_process(current_running_pid);
            if (p) {
                p->state = RUNNING;
                p->rr_quantum_left = TIME_QUANTUM;
                if (!is_silent) printf("CPU starts running PID %d (%s).\n", current_running_pid, p->name);
            } else {
                current_running_pid = -1;
            }
        } else {
            if (!is_silent) printf("CPU is IDLE.\n");
        }
    }
}

void run_full_simulation() {
    if (get_active_process_count() == 0) { printf("No processes to run. Use 'run' to create one.\n"); return; }

    printf("=== Starting Simulation ===\n");
    printf("--- Initial Process List ---\n");
    proc_list();
    printf("\n=== Gantt Chart (Max %d Ticks) ===\n", RUNSIM_MAX_TICKS);

    int tick_count = 0;
    int chart_line_len = 0;
    const int MAX_LINE_LEN = 15;
    int tick_row[MAX_LINE_LEN];
    int pid_row[MAX_LINE_LEN];

    while (get_active_process_count() > 0 && tick_count < RUNSIM_MAX_TICKS) {
        tick_count++;
        run_cpu_tick(1);

        tick_row[chart_line_len] = tick_count;
        pid_row[chart_line_len] = current_running_pid;
        chart_line_len++;

        if (chart_line_len == MAX_LINE_LEN || get_active_process_count() == 0 || tick_count == RUNSIM_MAX_TICKS) {
            printf("Tick: ");
            for(int i=0;i<chart_line_len;i++) printf("%02d | ", tick_row[i]);
            printf("\nPID:  ");
            for(int i=0;i<chart_line_len;i++) {
                if (pid_row[i]==-1) printf("-  | "); else printf("%d%s | ", pid_row[i], (pid_row[i]<10?" ":""));
            }
            printf("\n\n");
            chart_line_len = 0;
        }
    }

    printf("\n"); 
    if (get_active_process_count() > 0) {
        printf("=== Simulation Halted at %d Ticks ===\n", RUNSIM_MAX_TICKS);
    } else {
        printf("=== Simulation Finished ===\n");
    }
    
    printf("--- Final Process List ---\n");
    proc_list();
}

// --- 5. Simulated System Calls (Option A) ---
enum {
    SYS_RUN = 0, SYS_KILL, SYS_PS, SYS_MEM_DUMP,
    SYS_FS_LIST, SYS_FS_READ, SYS_FS_WRITE,
    SYS_TICK, SYS_GETPID, SYS_EXIT, SYS_FORK, SYS_UPTIME,
    SYS_MKDIR, SYS_CD, // NEW SYSCALLS
    SYS_COUNT
};

typedef struct { char name[100]; int priority; int time; } sys_run_args;
typedef struct { char filename[100]; char content[MAX_FILE_CONTENT]; } sys_write_args;
typedef long (*syscall_fn)(void *arg);

// Forward declarations
long sys_run_handler(void *arg);
long sys_kill_handler(void *arg);
long sys_ps_handler(void *arg);
long sys_memdump_handler(void *arg);
long sys_fs_list_handler(void *arg);
long sys_fs_read_handler(void *arg);
long sys_fs_write_handler(void *arg);
long sys_tick_handler(void *arg);
long sys_getpid_handler(void *arg);
long sys_exit_handler(void *arg);
long sys_fork_handler(void *arg);
long sys_uptime_handler(void *arg);
long sys_mkdir_handler(void *arg); // NEW
long sys_cd_handler(void *arg);    // NEW

syscall_fn syscall_table[SYS_COUNT] = {
    sys_run_handler, sys_kill_handler, sys_ps_handler, sys_memdump_handler,
    sys_fs_list_handler, sys_fs_read_handler, sys_fs_write_handler,
    sys_tick_handler, sys_getpid_handler, sys_exit_handler,
    sys_fork_handler, sys_uptime_handler,
    sys_mkdir_handler, sys_cd_handler // NEW
};

long syscall_dispatch(int nr, void *arg) {
    if (nr < 0 || nr >= SYS_COUNT) return -1;
    if (!syscall_table[nr]) return -1;
    return syscall_table[nr](arg);
}

// Handlers
long sys_run_handler(void *arg) { sys_run_args *a = (sys_run_args*)arg; if (!a) return -1; proc_create(a->name, a->priority, a->time); return 0; }
long sys_kill_handler(void *arg) { if (!arg) return -1; int pid = *(int*)arg; proc_kill(pid); return 0; }
long sys_ps_handler(void *arg) { proc_list(); return 0; }
long sys_memdump_handler(void *arg) { mem_dump(); return 0; }
long sys_fs_list_handler(void *arg) { fs_list_files(); return 0; }
long sys_fs_read_handler(void *arg) { if (!arg) return -1; char *filename = (char*)arg; fs_read_file(filename); return 0; }
long sys_fs_write_handler(void *arg) { if (!arg) return -1; sys_write_args *w = (sys_write_args*)arg; fs_write_file(w->filename, w->content); return 0; }
long sys_tick_handler(void *arg) { run_cpu_tick(0); return 0; }
long sys_getpid_handler(void *arg) { (void)arg; return current_running_pid; }
long sys_exit_handler(void *arg) { (void)arg; exit(0); return 0; }
long sys_mkdir_handler(void *arg) { if (!arg) return -1; fs_mkdir((char*)arg); return 0; } // NEW
long sys_cd_handler(void *arg) { if (!arg) return -1; fs_cd((char*)arg); return 0; }      // NEW

long sys_fork_handler(void *arg) {
    if (current_running_pid == -1) { printf("fork: No running process to fork.\n"); return -1; }
    PCB *parent = get_process(current_running_pid);
    if (!parent) return -1;
    int slot = find_free_process_slot(); if (slot == -1) { printf("fork: Process table full.\n"); return -1; }
    int child_pid = next_pid++;
    memcpy(&process_table[slot], parent, sizeof(PCB));
    process_table[slot].pid = child_pid;
    process_table[slot].state = READY;
    process_table[slot].total_runtime = 0;
    process_table[slot].rr_quantum_left = TIME_QUANTUM;
    if (parent->num_pages > 0) {
        process_table[slot].page_table = NULL; process_table[slot].num_pages = 0;
        int mem_needed = parent->mem_size;
        int base = mem_allocate(mem_needed, child_pid);
        process_table[slot].mem_addr = base;
    }
    queue_add(child_pid);
    printf("fork: Parent %d -> Child %d created.\n", parent->pid, child_pid);
    return child_pid;
}
long sys_uptime_handler(void *arg) { (void)arg; return kernel_uptime; }

// User-space wrappers
int u_run(const char *name, int pri, int time) { sys_run_args a; strncpy(a.name, name, sizeof(a.name)-1); a.name[sizeof(a.name)-1]='\0'; a.priority=pri; a.time=time; return (int)syscall_dispatch(SYS_RUN, &a); }
int u_kill(int pid) { return (int)syscall_dispatch(SYS_KILL, &pid); }
int u_ps() { return (int)syscall_dispatch(SYS_PS, NULL); }
int u_mem() { return (int)syscall_dispatch(SYS_MEM_DUMP, NULL); } // Note: u_mem() is not in help, memdump is
int u_fs_list() { return (int)syscall_dispatch(SYS_FS_LIST, NULL); }
int u_fs_read(const char *filename) { return (int)syscall_dispatch(SYS_FS_READ, (void*)filename); }
int u_fs_write(const char *filename, const char *content) { sys_write_args w; strncpy(w.filename, filename, sizeof(w.filename)-1); w.filename[sizeof(w.filename)-1]='\0'; strncpy(w.content, content, sizeof(w.content)-1); w.content[sizeof(w.content)-1]='\0'; return (int)syscall_dispatch(SYS_FS_WRITE, &w); }
int u_tick() { return (int)syscall_dispatch(SYS_TICK, NULL); }
int u_getpid() { return (int)syscall_dispatch(SYS_GETPID, NULL); }
int u_exit() { return (int)syscall_dispatch(SYS_EXIT, NULL); }
int u_fork() { return (int)syscall_dispatch(SYS_FORK, NULL); }
int u_uptime() { return (int)syscall_dispatch(SYS_UPTIME, NULL); }
int u_mkdir(const char* dirname) { return (int)syscall_dispatch(SYS_MKDIR, (void*)dirname); } // NEW
int u_cd(const char* dirname) { return (int)syscall_dispatch(SYS_CD, (void*)dirname); }       // NEW


// --- 6. The Shell and Main Loop ---
void print_help() {
    printf("--- SimOS Command List ---\n");
    printf("  help                       : Show this message\n");
    printf("  exit                       : Quit the Kernel\n");
    printf("  -- File System (HYBRID) --\n");
    printf("  ls                         : List files/dirs\n");
    printf("  mkdir <dir>                : Create a directory\n");
    printf("  cd <dir>                   : Change directory (use '..' to go up)\n");
    printf("  cat <file>                 : Read a file\n");
    printf("  echo <file> <content>      : Write/create a file\n");
    printf("  -- Memory --\n");
    printf("  memdump                    : Show physical frame map (LRU info)\n");
    printf("  -- Process & Scheduling --\n");
    printf("  run <name> <prio> <time|inf> : Create a new process (prio 1-100, time > 0 or inf)\n");
    printf("  ps                         : List running processes\n");
    printf("  kill <pid>                 : Terminate a process\n");
    printf("  tick                       : Run one CPU simulation step\n");
    printf("  runsim                     : Run full simulation with Gantt chart (max %d ticks)\n", RUNSIM_MAX_TICKS);
    printf("  fork                       : Fork the currently running process (simulated)\n");
    printf("  pid                        : Show PID of currently running process\n");
    printf("  uptime                     : Show kernel uptime (ticks)\n");
    printf("  setsched <rr|priority>     : Set scheduler (rr=Round Robin)\n");
    printf("---------------------------\n");
}

// NEW simple parser for `echo file content`
void parse_echo_command(char* input) {
    char* filename = strtok(input, " ");
    char* content = strtok(NULL, ""); // Get the rest of the line
    
    if (!filename || !content) {
        printf("Usage: echo <file> <content>\n");
        return;
    }
    // Simple trim leading space from content
    while (*content == ' ') content++;
    
    u_fs_write(filename, content);
}

// Helper to free all malloc'd page tables
void cleanup_processes() {
    for(int i=0; i < MAX_PROCESSES; i++) {
        if(process_table[i].page_table) {
            free(process_table[i].page_table);
            process_table[i].page_table = NULL;
        }
    }
}

int main() {
    char command_line[MAX_COMMAND_LEN];
    char* command;
    char* arg;

    fs_init();
    proc_init();
    init_frames();

    kernel_uptime = 0;

    printf("Type 'help' for commands. Type 'exit' to quit.\n");

    while (1) {
        char path_buffer[256]; // Increased buffer size
        get_current_path(path_buffer);
        printf("\nMyOS:%s> ", path_buffer);
        
        if (!fgets(command_line, MAX_COMMAND_LEN, stdin)) break;
        command_line[strcspn(command_line, "\n")] = 0;
        if (strlen(command_line) == 0) continue;

        char cmd_copy[MAX_COMMAND_LEN];
        strcpy(cmd_copy, command_line);
        
        command = strtok(cmd_copy, " ");
        if (!command) continue;
        
        // Get the rest of the line as the argument
        arg = strtok(NULL, ""); 

        if (strcmp(command, "help") == 0) print_help();
        else if (strcmp(command, "exit") == 0) { printf("Shutting down SimOS... Goodbye.\n"); break; }
        else if (strcmp(command, "ls") == 0) { u_fs_list(); }
        else if (strcmp(command, "cat") == 0) { if (arg) u_fs_read(arg); else printf("cat: Missing filename.\n"); }
        else if (strcmp(command, "mkdir") == 0) { if (arg) u_mkdir(arg); else printf("mkdir: Missing directory name.\n"); }
        else if (strcmp(command, "cd") == 0) { if (arg) u_cd(arg); else printf("cd: Missing directory name.\n"); }
        else if (strcmp(command, "echo") == 0) { if (arg) parse_echo_command(arg); else printf("Usage: echo <file> <content>\n"); }
        else if (strcmp(command, "memdump") == 0) { mem_dump(); }
        else if (strcmp(command, "ps") == 0) { u_ps(); }
        else if (strcmp(command, "run") == 0) {
            if (!arg) {
                 printf("Usage: run <name> <priority> <time|inf>\n");
                 continue;
            }
            char* name = strtok(arg, " "); char* pri_str = strtok(NULL, " "); char* time_str = strtok(NULL, " ");
            if (name && pri_str && time_str) {
                int burst_time;
                if (strcmp(time_str, "inf") == 0) {
                    burst_time = -1; // -1 represents infinite
                } else {
                    burst_time = atoi(time_str);
                }
                if (burst_time > 0 || burst_time == -1) u_run(name, atoi(pri_str), burst_time);
                else printf("run: Burst time must be > 0 or 'inf'\n");
            } else printf("Usage: run <name> <priority> <time|inf>\n");
        }
        else if (strcmp(command, "kill") == 0) { if (arg) u_kill(atoi(arg)); else printf("Usage: kill <pid>\n"); }
        else if (strcmp(command, "tick") == 0) { printf("--- Running 1 CPU Tick ---\n"); u_tick(); proc_list(); }
        else if (strcmp(command, "runsim") == 0) run_full_simulation();
        else if (strcmp(command, "setsched") == 0) { if (arg) { if (strcmp(arg, "rr") == 0) { current_scheduler = ROUND_ROBIN; printf("Scheduler set to Round Robin.\n"); } else if (strcmp(arg, "priority") == 0) { current_scheduler = PRIORITY; printf("Scheduler set to Priority.\n"); } else printf("Usage: setsched <rr|priority>\n"); } else printf("Usage: setsched <rr|priority>\n"); }
        else if (strcmp(command, "fork") == 0) { int child = u_fork(); if (child > 0) printf("fork: created child PID %d\n", child); else printf("fork failed\n"); }
        else if (strcmp(command, "pid") == 0) { int pid = u_getpid(); printf("Current PID: %d\n", pid); }
        else if (strcmp(command, "uptime") == 0) { int up = u_uptime(); printf("Uptime (ticks): %d\n", up); }
        else { printf("Unknown command: '%s'. Type 'help' for a list.\n", command); }
    }

    // Cleanup allocated page tables
    cleanup_processes();

    return 0;
}