#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <stdarg.h>

#ifdef _WIN32
#include <direct.h>
#endif

// --- SDL INCLUDES AND GLOBALS ---
#include <SDL2/SDL.h>
#include <SDL2/SDL_ttf.h>

#define WINDOW_WIDTH 800
#define WINDOW_HEIGHT 600
#define PROMPT_BASE "MyOS:"
#define FONT_SIZE 14
#define MAX_LOG_LINES 100 // Maximum lines of history to keep
#define LOG_LINE_LENGTH 512 
#define FONT_PATH "monofont.ttf" 

// --- System-Wide Constants (Original) ---
#define RAM_SIZE 640 
#define PAGE_SIZE 64 
#define NUM_FRAMES (RAM_SIZE / PAGE_SIZE) 
#define MAX_VFS_NODES 50 
#define MAX_PROCESSES 10 
#define TIME_QUANTUM 4 
#define MAX_COMMAND_LEN 256
#define MAX_FILE_CONTENT 512
#define RUNSIM_MAX_TICKS 100
#define MAX_CHILDREN_PER_DIR 10

// --- SDL/Terminal State Globals ---
SDL_Window* gWindow = NULL;
SDL_Renderer* gRenderer = NULL;
TTF_Font* gFont = NULL;

char log_history[MAX_LOG_LINES][LOG_LINE_LENGTH];
int log_count = 0;
char input_buffer[MAX_COMMAND_LEN] = {0};
int cursor_pos = 0;


// --- 0. Core Data Structures (Original) ---

typedef struct {
    int owner_pid;
    int owner_page;
    unsigned long last_used;
    char data[PAGE_SIZE];
} Frame;

typedef enum { NEW, READY, RUNNING, TERMINATED } ProcessState;

typedef enum { NODE_FILE, NODE_DIR } NodeType;

typedef struct VFSNode {
    char name[100];
    NodeType type;
    int in_use;
    struct VFSNode* parent;
    struct VFSNode* children[MAX_CHILDREN_PER_DIR];
    int child_count;
    char content[MAX_FILE_CONTENT];
} VFSNode;


typedef struct PCB {
    int pid;
    char name[100];
    ProcessState state;
    int priority;
    int mem_addr;
    int mem_size;
    int requested_runtime;
    int total_runtime;
    int rr_quantum_left;
    int *page_table;
    int num_pages;
} PCB;

// --- Global Variables (Original) ---
Frame physical_frames[NUM_FRAMES];
unsigned long lru_counter = 1;
int kernel_uptime = 0;
int next_pid = 1;
PCB process_table[MAX_PROCESSES];
int current_running_pid = -1;

VFSNode vfs_nodes[MAX_VFS_NODES];
int vfs_node_count = 0;
VFSNode* vfs_root = NULL;
VFSNode* current_directory = NULL;

// --- Function Prototypes (for the parser) ---
// Note: These must be declared before they are used in process_command.
int process_command(char* command_line);
void proc_create(const char* name, int priority, int burst_time);
void proc_kill(int pid);
void run_cpu_tick(int is_silent);
void run_full_simulation();
void fs_init();
void proc_init();
void init_frames();
void cleanup_processes();
void get_current_path(char* buffer);

// --- SDL UTILITY FUNCTIONS ---

// Global Print Replacement Function (Replaces all printf)
void kernel_log_to_gui(const char* format, ...) {
    char buffer[LOG_LINE_LENGTH];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, LOG_LINE_LENGTH, format, args);
    va_end(args);

    if (log_count < MAX_LOG_LINES) {
        strncpy(log_history[log_count], buffer, LOG_LINE_LENGTH - 1);
        log_history[log_count][LOG_LINE_LENGTH - 1] = '\0';
        log_count++;
    } else {
        // Scroll: shift all lines up, drop the oldest
        memmove(log_history[0], log_history[1], (MAX_LOG_LINES - 1) * LOG_LINE_LENGTH);
        strncpy(log_history[MAX_LOG_LINES - 1], buffer, LOG_LINE_LENGTH - 1);
        log_history[MAX_LOG_LINES - 1][LOG_LINE_LENGTH - 1] = '\0';
    }
}
#define printf kernel_log_to_gui // Global replacement!

void draw_text(const char* text, int x, int y, SDL_Color color) {
    if (!gFont || !gRenderer || !text || text[0] == '\0') return;

    // Check if TTF_RenderText_Solid returns NULL due to empty string
    if (TTF_RenderText_Solid(gFont, text, color) == NULL) {
        if (TTF_GetError() && strcmp(TTF_GetError(), "Text has zero width") != 0) {
            // Error handling, but suppress the "zero width" warning common with fonts
        }
        return;
    }

    SDL_Surface* textSurface = TTF_RenderText_Solid(gFont, text, color);
    if (!textSurface) return;

    SDL_Texture* textTexture = SDL_CreateTextureFromSurface(gRenderer, textSurface);
    SDL_Rect renderQuad = { x, y, textSurface->w, textSurface->h };

    SDL_RenderCopy(gRenderer, textTexture, NULL, &renderQuad);
    SDL_DestroyTexture(textTexture);
    SDL_FreeSurface(textSurface);
}

int init_sdl() {
    if (SDL_Init(SDL_INIT_VIDEO) < 0) { printf("SDL_Init failed: %s\n", SDL_GetError()); return 0; }
    if (TTF_Init() == -1) { printf("TTF_Init failed: %s\n", TTF_GetError()); return 0; } 
    
    gWindow = SDL_CreateWindow("Boot Creashers Kernel", 
                               SDL_WINDOWPOS_UNDEFINED, 
                               SDL_WINDOWPOS_UNDEFINED, 
                               WINDOW_WIDTH, WINDOW_HEIGHT, 
                               SDL_WINDOW_SHOWN);
    if (!gWindow) { printf("SDL_CreateWindow failed: %s\n", SDL_GetError()); return 0; }
    
    gRenderer = SDL_CreateRenderer(gWindow, -1, SDL_RENDERER_ACCELERATED);
    if (!gRenderer) { printf("SDL_CreateRenderer failed: %s\n", SDL_GetError()); return 0; }
    
    gFont = TTF_OpenFont(FONT_PATH, FONT_SIZE);
    if (!gFont) { printf("TTF Error: Could not load %s. Place it next to the executable.\n", FONT_PATH); return 0; }
    
    return 1;
}

void close_sdl() {
    if (gFont) TTF_CloseFont(gFont);
    if (gRenderer) SDL_DestroyRenderer(gRenderer);
    if (gWindow) SDL_DestroyWindow(gWindow);
    TTF_Quit();
    SDL_Quit();
}

void render_screen() {
    SDL_Color white = {255, 255, 255, 255};
    SDL_Color prompt_color = {0, 255, 0, 255}; // Green for prompt
    int line_height = FONT_SIZE + 2;
    int max_visible_lines = (WINDOW_HEIGHT / line_height) - 1;
    
    SDL_SetRenderDrawColor(gRenderer, 0, 0, 0, 255); // Black background
    SDL_RenderClear(gRenderer);

    // 1. Draw History
    int start_line = (log_count > max_visible_lines) ? (log_count - max_visible_lines) : 0;
    for (int i = start_line; i < log_count; i++) {
        draw_text(log_history[i], 5, (i - start_line) * line_height, white);
    }
    
    // 2. Draw Input Prompt
    int input_y = WINDOW_HEIGHT - line_height;
    
    char path_buffer[256];
    get_current_path(path_buffer); 
    
    char prompt_string[300];
    snprintf(prompt_string, 300, "%s%s> ", PROMPT_BASE, path_buffer);
    
    // Draw the full prompt + current input
    char current_line[MAX_COMMAND_LEN + 300];
    snprintf(current_line, MAX_COMMAND_LEN + 300, "%s%s", prompt_string, input_buffer);
    draw_text(current_line, 5, input_y, prompt_color);

    // 3. Draw Cursor (Conceptual: a simple block at the cursor position)
    // Calculate cursor X position based on prompt width + input text width
    if (gFont) {
        int prompt_width = 0;
        TTF_SizeText(gFont, prompt_string, &prompt_width, NULL);
        
        int input_text_width = 0;
        char cursor_text[MAX_COMMAND_LEN];
        strncpy(cursor_text, input_buffer, cursor_pos);
        cursor_text[cursor_pos] = '\0';
        TTF_SizeText(gFont, cursor_text, &input_text_width, NULL);

        int cursor_x = 5 + prompt_width + input_text_width;
        
        SDL_SetRenderDrawColor(gRenderer, 255, 255, 255, 255);
        SDL_Rect cursor_rect = { cursor_x, input_y + 1, FONT_SIZE / 2, line_height - 2 };
        SDL_RenderFillRect(gRenderer, &cursor_rect);
    }
    
    SDL_RenderPresent(gRenderer);
}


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

// --- 2. Hierarchical File System ---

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
    for (int i = 0; i < MAX_VFS_NODES; i++) {
        vfs_nodes[i].in_use = 0;
    }
    vfs_node_count = 0;
    
    vfs_root = vfs_new_node("/", NODE_DIR, NULL);
    current_directory = vfs_root;
    
    VFSNode* home_dir = vfs_new_node("home", NODE_DIR, vfs_root);
    vfs_root->children[vfs_root->child_count++] = home_dir;
    
    VFSNode* welcome_file = vfs_new_node("welcome.txt", NODE_FILE, home_dir);
    strcpy(welcome_file->content, "Welcome to SimOS! We now have directories!");
    home_dir->children[home_dir->child_count++] = welcome_file;
}

VFSNode* fs_find_node_in_dir(const char* name, VFSNode* parent) {
    for (int i = 0; i < parent->child_count; i++) {
        if (strcmp(parent->children[i]->name, name) == 0) {
            return parent->children[i];
        }
    }
    return NULL;
}

void fs_list_files() {
    printf("--- Contents of %s ---\n", current_directory->name);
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
        printf("cat: File not found: %s\n", filename);
    } else if (node->type == NODE_DIR) {
        printf("cat: '%s' is a directory.\n", filename);
    } else {
        printf("%s\n", node->content);
    }
}

void fs_write_file(const char* filename, const char* content) {
    VFSNode* node = fs_find_node_in_dir(filename, current_directory);
    
    if (node == NULL) { 
        if (current_directory->child_count >= MAX_CHILDREN_PER_DIR) {
            printf("echo: Directory '%s' is full.\n", current_directory->name);
            return;
        }
        node = vfs_new_node(filename, NODE_FILE, current_directory);
        if (node == NULL) {
            printf("echo: Disk is full (max nodes reached).\n");
            return;
        }
        current_directory->children[current_directory->child_count++] = node;
    }
    
    if (node->type == NODE_DIR) {
        printf("echo: Cannot write to directory '%s'.\n", filename);
        return;
    }
    
    strncpy(node->content, content, MAX_FILE_CONTENT - 1);
    node->content[MAX_FILE_CONTENT - 1] = '\0';
    printf("File saved: %s\n", filename);
    
    FILE* real_file = fopen(filename, "w");
    if (real_file == NULL) {
        printf("Error: Could not create file '%s' on your laptop.\n", filename);
    } else {
        fprintf(real_file, "%s", content);
        fclose(real_file);
        printf("File saved to your laptop: %s\n", filename);
    }
}

void fs_mkdir(const char* dirname) {
    if (fs_find_node_in_dir(dirname, current_directory) != NULL) {
        printf("mkdir: '%s' already exists.\n", dirname);
        return;
    }
    if (current_directory->child_count >= MAX_CHILDREN_PER_DIR) {
        printf("mkdir: Directory '%s' is full.\n", current_directory->name);
        return;
    }
    VFSNode* new_dir = vfs_new_node(dirname, NODE_DIR, current_directory);
    if (new_dir == NULL) {
        printf("mkdir: Disk is full (max nodes reached).\n");
        return;
    }
    current_directory->children[current_directory->child_count++] = new_dir;
    printf("Directory created: %s\n", dirname);
    
    int result;
    #ifdef _WIN32
        result = _mkdir(dirname);
    #else
        result = mkdir(dirname, 0755); 
    #endif

    if (result == 0) {
        printf("Directory created on your laptop: %s\n", dirname);
    } else {
        printf("Note: Could not create directory '%s' (it might already exist).\n", dirname);
    }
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
        printf("cd: Directory not found: %s\n", dirname);
    } else if (node->type == NODE_FILE) {
        printf("cd: '%s' is not a directory.\n", dirname);
    } else {
        current_directory = node;
    }
}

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
    
    strcpy(buffer, "");
    for (int i = depth - 1; i >= 0; i--) {
        strcat(buffer, "/");
        strcat(buffer, path_part[i]);
    }
    if (depth == 0) {
        strcpy(buffer, "/");
    }
}


// --- 3. Process & Scheduler ---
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
    int mem_size = 100;

    process_table[p_idx].pid = pid;
    strncpy(process_table[p_idx].name, name, 99);
    process_table[p_idx].name[99]='\0';
    process_table[p_idx].state = READY;
    process_table[p_idx].priority = priority;
    process_table[p_idx].mem_size = mem_size;
    process_table[p_idx].requested_runtime = burst_time;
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
            
            // Format string to match original structure
            char line_output[LOG_LINE_LENGTH];
            snprintf(line_output, LOG_LINE_LENGTH, "%d  %-10s  %s      %d  %-7s  %d",
                     process_table[i].pid, process_table[i].name, s, process_table[i].priority,
                     time_str, process_table[i].mem_addr);
            printf("%s\n", line_output);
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
                // Preemption check for Priority (only relevant if not RR)
                if (current_scheduler == PRIORITY) {
                    int highest_ready_pid = queue_find_highest_priority();
                    if (highest_ready_pid != -1) {
                        PCB *hr = get_process(highest_ready_pid);
                        if (hr && hr->priority < p->priority) {
                            // Preempt current process (not standard non-preemptive priority, but simple impl.)
                            if (!is_silent) printf("Preemption: PID %d (Pri %d) is running, but PID %d (Pri %d) is ready.\n", current_running_pid, p->priority, hr->pid, hr->priority);
                        }
                    }
                }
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

    printf("=== Starting Scheduler ===\n");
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
            // This is the tricky part: printing the Gantt chart lines
            char line1[LOG_LINE_LENGTH] = "Tick: ";
            char line2[LOG_LINE_LENGTH] = "PID:  ";
            
            for(int i=0;i<chart_line_len;i++) {
                char temp[10];
                snprintf(temp, 10, "%02d | ", tick_row[i]);
                strncat(line1, temp, LOG_LINE_LENGTH - strlen(line1) - 1);
                
                if (pid_row[i]==-1) {
                    strncat(line2, "-  | ", LOG_LINE_LENGTH - strlen(line2) - 1);
                } else {
                    snprintf(temp, 10, "%d%s | ", pid_row[i], (pid_row[i]<10?" ":""));
                    strncat(line2, temp, LOG_LINE_LENGTH - strlen(line2) - 1);
                }
            }
            printf("%s\n", line1);
            printf("%s\n\n", line2);
            chart_line_len = 0;
        }
    }

    printf("\n"); 
    if (get_active_process_count() > 0) {
        printf("=== Scheduler Halted at %d Ticks ===\n", RUNSIM_MAX_TICKS);
    } else {
        printf("=== Scheduler Finished ===\n");
    }
    
    printf("--- Final Process List ---\n");
    proc_list();
}

// --- 5. System Calls (Option A) ---
enum {
    SYS_RUN = 0, SYS_KILL, SYS_PS, SYS_MEM_DUMP,
    SYS_FS_LIST, SYS_FS_READ, SYS_FS_WRITE,
    SYS_TICK, SYS_GETPID, SYS_EXIT, SYS_FORK, SYS_UPTIME,
    SYS_MKDIR, SYS_CD,
    SYS_COUNT
};

typedef struct { char name[100]; int priority; int time; } sys_run_args;
typedef struct { char filename[100]; char content[MAX_FILE_CONTENT]; } sys_write_args;
typedef long (*syscall_fn)(void *arg);

// Forward declarations of handlers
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
long sys_mkdir_handler(void *arg); 
long sys_cd_handler(void *arg); 

syscall_fn syscall_table[SYS_COUNT] = {
    sys_run_handler, sys_kill_handler, sys_ps_handler, sys_memdump_handler,
    sys_fs_list_handler, sys_fs_read_handler, sys_fs_write_handler,
    sys_tick_handler, sys_getpid_handler, sys_exit_handler,
    sys_fork_handler, sys_uptime_handler,
    sys_mkdir_handler, sys_cd_handler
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
long sys_exit_handler(void *arg) { (void)arg; return 1; } // Signal exit in GUI loop
long sys_mkdir_handler(void *arg) { if (!arg) return -1; fs_mkdir((char*)arg); return 0; }
long sys_cd_handler(void *arg) { if (!arg) return -1; fs_cd((char*)arg); return 0; } 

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
int u_mem() { return (int)syscall_dispatch(SYS_MEM_DUMP, NULL); }
int u_fs_list() { return (int)syscall_dispatch(SYS_FS_LIST, NULL); }
int u_fs_read(const char *filename) { return (int)syscall_dispatch(SYS_FS_READ, (void*)filename); }
int u_fs_write(const char *filename, const char *content) { sys_write_args w; strncpy(w.filename, filename, sizeof(w.filename)-1); w.filename[sizeof(w.filename)-1]='\0'; strncpy(w.content, content, sizeof(w.content)-1); w.content[sizeof(w.content)-1]='\0'; return (int)syscall_dispatch(SYS_FS_WRITE, &w); }
int u_tick() { return (int)syscall_dispatch(SYS_TICK, NULL); }
int u_getpid() { return (int)syscall_dispatch(SYS_GETPID, NULL); }
int u_exit() { return (int)syscall_dispatch(SYS_EXIT, NULL); }
int u_fork() { return (int)syscall_dispatch(SYS_FORK, NULL); }
int u_uptime() { return (int)syscall_dispatch(SYS_UPTIME, NULL); }
int u_mkdir(const char* dirname) { return (int)syscall_dispatch(SYS_MKDIR, (void*)dirname); } 
int u_cd(const char* dirname) { return (int)syscall_dispatch(SYS_CD, (void*)dirname); } 

// --- 6. The Shell and Command Parsing (SDL Adaptation) ---
void print_help() {
    printf("--- SimOS Command List ---\n");
    printf("  help                         : Show this message\n");
    printf("  exit                         : Quit the OS\n");
    printf("  -- File System (HYBRID) --\n");
    printf("  ls                           : List files/dirs\n");
    printf("  mkdir <dir>                  : Create a directory (and on host)\n");
    printf("  cd <dir>                     : Change directory (use '..' to go up)\n");
    printf("  cat <file>                   : Read a file\n");
    printf("  echo <file> <content>        : Write/create a file (and on host)\n");
    printf("  -- Memory --\n");
    printf("  memdump                      : Show physical frame map (LRU info)\n");
    printf("  -- Process & Scheduling --\n");
    printf("  run <name> <prio> <time|inf> : Create a new process (prio 1-100, time > 0 or inf)\n");
    printf("  ps                           : List running processes\n");
    printf("  kill <pid>                   : Terminate a process\n");
    printf("  tick                         : Run one CPU step\n");
    printf("  runsim                       : Run full scheduler task with Gantt chart (max %d ticks)\n", RUNSIM_MAX_TICKS);
    printf("  fork                         : Fork the currently running process\n");
    printf("  pid                          : Show PID of currently running process\n");
    printf("  uptime                       : Show kernel uptime (ticks)\n");
    printf("  setsched <rr|priority>       : Set scheduler (rr=Round Robin)\n");
    printf("---------------------------\n");
}

void parse_echo_command(char* input) {
    char* filename = strtok(input, " ");
    char* content = strtok(NULL, ""); 
    
    if (!filename || !content) {
        printf("Usage: echo <file> <content>\n");
        return;
    }
    while (*content == ' ') content++;
    
    u_fs_write(filename, content);
}

void cleanup_processes() {
    for(int i=0; i < MAX_PROCESSES; i++) {
        if(process_table[i].page_table) {
            free(process_table[i].page_table);
            process_table[i].page_table = NULL;
        }
    }
}

int process_command(char* command_line) {
    if (strlen(command_line) == 0) return 0;

    char cmd_copy[MAX_COMMAND_LEN];
    strncpy(cmd_copy, command_line, MAX_COMMAND_LEN - 1);
    cmd_copy[MAX_COMMAND_LEN - 1] = '\0';
    
    char* command = strtok(cmd_copy, " ");
    char* arg = strtok(NULL, ""); 

    if (!command) return 0;
    
    if (strcmp(command, "help") == 0) print_help();
    else if (strcmp(command, "exit") == 0) { printf("Shutting down SimOS... Goodbye.\n"); return u_exit(); }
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
            return 0;
        }
        char temp_arg[MAX_COMMAND_LEN];
        strncpy(temp_arg, arg, MAX_COMMAND_LEN);
        char* name = strtok(temp_arg, " "); char* pri_str = strtok(NULL, " "); char* time_str = strtok(NULL, " ");
        if (name && pri_str && time_str) {
            int burst_time;
            if (strcmp(time_str, "inf") == 0) {
                burst_time = -1;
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
    else if (strcmp(command, "setsched") == 0) { 
        if (arg) { 
            if (strcmp(arg, "rr") == 0) { current_scheduler = ROUND_ROBIN; printf("Scheduler set to Round Robin.\n"); } 
            else if (strcmp(arg, "priority") == 0) { current_scheduler = PRIORITY; printf("Scheduler set to Priority.\n"); } 
            else printf("Usage: setsched <rr|priority>\n"); 
        } else printf("Usage: setsched <rr|priority>\n"); 
    }
    else if (strcmp(command, "fork") == 0) { int child = u_fork(); if (child > 0) printf("fork: created child PID %d\n", child); else printf("fork failed\n"); }
    else if (strcmp(command, "pid") == 0) { int pid = u_getpid(); printf("Current PID: %d\n", pid); }
    else if (strcmp(command, "uptime") == 0) { int up = u_uptime(); printf("Uptime (ticks): %d\n", up); }
    else { printf("Unknown command: '%s'. Type 'help' for a list.\n", command); }
    
    return 0;
}

// --- NEW SDL MAIN LOOP (Replaces Original main) ---

int main(int argc, char* argv[]) {
    // 1. Core Kernel Initialization
    fs_init();
    proc_init();
    init_frames();
    kernel_uptime = 0;

    // 2. SDL Initialization
    if (!init_sdl()) {
        printf("SDL Initialization failed. Please check the SDL error log and ensure 'monofont.ttf' is present.\n");
        cleanup_processes();
        return 1;
    }
    
    SDL_StartTextInput(); // Enable text input events

    // Initial Welcome Message
    printf("=================================================================\n");
    printf(" ____    ____   ____    _____   ____    \n");
    printf("| __ )  / __ \\ / __ \\  |_  _| / ___| \n");
    printf("| _ \\ | |  | || |  |||   | |   \\___ \\\n");
    printf("| |_) || |__| || |__| || | |      ___) \n");
    printf("|____/  \\____/  \\____/   |_|   |____/ \n");
    printf("  ____  ____    _   ____  _  _  ____    ____  ____  ____ \n");
    printf(" / ___| | _ \\  / \\  / ___| | | | | / ___|  / ___| / ___| / ___|\n");
    printf("| |    | |_) |/ _ \\ \\___ \\ | |_| | \\___ \\ | |    \\___ \\ \\___ \\ \n");
    printf("| |___ | _ </ ___ \\ ___) || _  |  ___) || |___   ___) | ___) |\n");
    printf(" \\____| |_| \\_/ /   \\_\\____/ |_| |_| |____/  \\____| |____/ |____/ \n");
    printf("\n");
    printf("Welcome to BootCrashers Operating System Kernel! (Graphical Mode)\n");
    printf("Type 'help' for commands. Type 'exit' to quit.\n");
    printf("=================================================================\n");

    // 3. Main Event Loop
    SDL_Event e;
    int quit = 0;
    while (!quit) {
        while (SDL_PollEvent(&e) != 0) {
            if (e.type == SDL_QUIT) {
                quit = 1;
            } else if (e.type == SDL_KEYDOWN) {
                if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_KP_ENTER) {
                    char command_to_execute[MAX_COMMAND_LEN];
                    strncpy(command_to_execute, input_buffer, MAX_COMMAND_LEN);
                    
                    // 1. Log the command line before clearing input
                    char full_input_line[MAX_COMMAND_LEN + 300];
                    char path_buffer[256];
                    get_current_path(path_buffer);
                    snprintf(full_input_line, MAX_COMMAND_LEN + 300, "%s%s> %s", PROMPT_BASE, path_buffer, command_to_execute);

                    // Add command to history
                    kernel_log_to_gui("%s", full_input_line);
                    
                    // 2. Execute command
                    if (process_command(command_to_execute)) {
                        quit = 1; 
                    }

                    // 3. Clear input buffer
                    memset(input_buffer, 0, MAX_COMMAND_LEN);
                    cursor_pos = 0;

                } else if (e.key.keysym.sym == SDLK_BACKSPACE) {
                    if (cursor_pos > 0) {
                        input_buffer[--cursor_pos] = '\0';
                    }
                }
            } else if (e.type == SDL_TEXTINPUT) {
                // Handle text input (regular characters)
                if (cursor_pos < MAX_COMMAND_LEN - 1) {
                    input_buffer[cursor_pos] = e.text.text[0]; // Assuming single character input
                    input_buffer[++cursor_pos] = '\0';
                }
            }
        }

        // 4. Drawing Phase
        render_screen();
        SDL_Delay(10); 
    }

    // 5. Cleanup
    SDL_StopTextInput();
    cleanup_processes();
    close_sdl();
    
    return 0;
}