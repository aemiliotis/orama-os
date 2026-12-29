#include "os.h"
File files[MAX_FILES];

int fs_child(int dir, int n) {
    for (int i = 1; i < MAX_FILES; i++)
        if (files[i].used && files[i].parent == dir && n-- == 0) return i;
    return -1;
}
int fs_count(int dir) { int n = 0; while (fs_child(dir, n) >= 0) n++; return n; }

static int find_in(int dir, const char *name) {
    if (!strcmp(name, ".")) return dir;
    if (!strcmp(name, "..")) return files[dir].parent;
    for (int i = 1; i < MAX_FILES; i++)
        if (files[i].used && files[i].parent == dir && !strcmp(files[i].name, name)) return i;
    return -1;
}

/* walk all but the last component; returns the parent dir and copies the leaf name */
static int resolve(int cwd, const char *path, char *leaf) {
    int d = cwd;
    if (*path == '/') d = 0;
    for (;;) {
        while (*path == '/') path++;
        int n = 0;
        while (*path && *path != '/') { if (n >= MAX_NAME - 1) return -1; leaf[n++] = *path++; }
        leaf[n] = 0;
        while (*path == '/') path++;
        if (!*path) return d;
        d = find_in(d, leaf);
        if (d < 0 || !files[d].is_dir) return -1;
    }
}
int fs_lookup(int cwd, const char *path) {
    char leaf[MAX_NAME];
    int d = resolve(cwd, path, leaf);
    if (d < 0) return -1;
    return leaf[0] ? find_in(d, leaf) : d;
}
static int valid(const char *n) { return n[0] && strcmp(n, ".") && strcmp(n, ".."); }

int fs_make(int cwd, const char *path, int is_dir) {
    char leaf[MAX_NAME];
    int d = resolve(cwd, path, leaf);
    if (d < 0 || !valid(leaf) || find_in(d, leaf) >= 0) return -1;
    for (int i = 1; i < MAX_FILES; i++)
        if (!files[i].used) {
            memset(&files[i], 0, sizeof(File));
            scopy(files[i].name, leaf, MAX_NAME);
            files[i].used = 1; files[i].is_dir = is_dir; files[i].parent = d;
            return i;
        }
    return -1;
}
int fs_remove(int n) {
    if (n <= 0 || (files[n].is_dir && fs_count(n))) return -1;
    files[n].used = 0;
    return 0;
}
int fs_move(int n, int cwd, const char *path) {
    char leaf[MAX_NAME];
    int t = fs_lookup(cwd, path), d;
    if (n <= 0) return -1;
    if (t >= 0 && files[t].is_dir) { d = t; scopy(leaf, files[n].name, MAX_NAME); }
    else d = resolve(cwd, path, leaf);
    if (d < 0 || !valid(leaf) || find_in(d, leaf) >= 0) return -1;
    for (int p = d; p; p = files[p].parent) if (p == n) return -1;   /* into itself */
    files[n].parent = d;
    scopy(files[n].name, leaf, MAX_NAME);
    return 0;
}
int fs_write(int n, const char *data, int len) {
    if (n <= 0 || files[n].is_dir) return -1;
    files[n].size = 0;
    return fs_append(n, data, len);
}
int fs_append(int n, const char *data, int len) {
    if (n <= 0 || files[n].is_dir) return -1;
    File *f = &files[n];
    if (len > MAX_SIZE - 1 - f->size) len = MAX_SIZE - 1 - f->size;
    memmove(f->data + f->size, data, len);
    f->size += len;
    f->data[f->size] = 0;
    return len;
}
void fs_path(int n, char *out, int cap) {
    int chain[MAX_FILES], d = 0;
    for (; n && d < MAX_FILES; n = files[n].parent) chain[d++] = n;
    scopy(out, d ? "" : "/", cap);
    while (d) { sadd(out, "/", cap); sadd(out, files[chain[--d]].name, cap); }
}

static void seed(const char *path, const char *text) { fs_write(fs_make(0, path, 0), text, strlen(text)); }

void fs_init(void) {
    memset(files, 0, sizeof(files));
    files[0].used = files[0].is_dir = 1;
    fs_make(0, "home", 1);
    fs_make(0, "programs", 1);
    batch_seed();
    seed("readme.txt", "Welcome to " OS_VERSION " – offline AI desktop agent.\n\n"
                       "Assistant: type a task in English. Press d for the live productivity demo,\n"
                       "m for autonomous mode. Esc stops. F1 = help. Type save to persist files.\n");
    seed("home/notes.txt",
         "Ops checklist\n"
         "1. Run productivity demo (Assistant, key d)\n"
         "2. Enable autonomous mode for unattended work\n"
         "3. Create client folder structure under /home/projects\n"
         "4. Export status and archive under /home/archive\n"
         "5. save to disk before power-off\n");
    seed("home/playbook.txt",
         "Sales pilot playbook\n"
         "- Offline model (~22 MB) runs inside the OS\n"
         "- Human-paced typing and mouse for visible trust\n"
         "- Tools: files, terminal, editor, calc, browser, Wi-Fi\n"
         "- Batch scripts under /batch for repeatable workflows\n"
         "- Demo loops forever for continuous presentation\n");
    seed("programs/hello.bas", "10 PRINT \"HELLO FROM ORAMA OS\"\n20 LET X = 2+3*4\n30 PRINT \"X = \"; X\n");
    seed("programs/primes.bas", "10 FOR N = 2 TO 60\n20 FOR D = 2 TO N-1\n30 IF N % D = 0 THEN 70\n"
                                "40 NEXT D\n50 PRINT N; \" \";\n70 NEXT N\n80 PRINT\n");
    seed("programs/table.bas", "10 FOR I = 1 TO 10\n20 PRINT \"7 x \"; I; \" = \"; 7*I\n30 NEXT I\n");
}
