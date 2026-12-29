/* Shared kernel interface */
#ifndef OS_H
#define OS_H
#include <stdint.h>
#include <stddef.h>

#define OS_VERSION "Orama OS 4.0"
#define SCR_W 800
#define SCR_H 600
#define TOPBAR_H 0
#define DOCK_H 24
#define TITLE_H 30

/* strings */
void *memset(void *d, int c, size_t n);
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
void scopy(char *d, const char *s, int cap);    /* always terminates */
void sadd(char *d, const char *s, int cap);
void saddn(char *d, int v, int cap);
void itoa(int v, char *out);
char *contains(const char *hay, const char *needle);

/* graphics: everything draws to an 800x600 backbuffer, clipped */
void fb_init(void *addr, int w, int h, int pitch, int bpp);
void fb_clip(int x, int y, int w, int h);
void fb_noclip(void);
void fb_pixel(int x, int y, uint32_t c);
void fb_rect(int x, int y, int w, int h, uint32_t c);
void fb_frame(int x, int y, int w, int h, uint32_t c);
void fb_gradient(int x, int y, int w, int h, uint32_t top, uint32_t bot);
void fb_char(int x, int y, char ch, uint32_t c, int scale);
void fb_text(int x, int y, const char *s, uint32_t c);
void fb_text_big(int x, int y, const char *s, uint32_t c, int scale);
void fb_round(int x, int y, int w, int h, int r, uint32_t c, int alpha);
void fb_present(int cursor_x, int cursor_y);
typedef struct { int w, h; const uint8_t *a; } Logo;
extern const Logo logo_small, logo_mid, logo_big;  /* the Orama OS mark (logo.c) */
void fb_logo(int x, int y, const Logo *l, uint32_t c, int alpha);   /* alpha 0..256 */

/* input */
enum { K_UP = 128, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_DEL, K_PGUP, K_PGDN, K_F1, K_ALTTAB };
#define CTRL(c) ((c) - 'a' + 1)
void kbd_scancode(uint8_t sc);
int kbd_get(void);
void mouse_init(void);
void mouse_byte(uint8_t b);
void mouse_state(int *x, int *y, int *buttons);
void mouse_move(int dx, int dy, int buttons);    /* dy grows downwards */

/* time and hardware */
extern volatile uint32_t ticks;                 /* 100 Hz */
extern uint32_t mem_kb;
typedef struct { int sec, min, hour, day, month, year; } DateTime;
void rtc_read(DateTime *t);
void fmt_time(char *out, const DateTime *t);    /* HH:MM:SS */
void fmt_date(char *out, const DateTime *t);    /* YYYY-MM-DD */
void beep(void);
void tone(int hz);                               /* 0 = silence; stops by itself */
void sound_poll(void);
void reboot(void);
void poweroff(void);
int rand_n(int n);

/* filesystem: node 0 is the root directory */
#define MAX_FILES 64
#define MAX_NAME 32
#define MAX_SIZE 4096
typedef struct { char name[MAX_NAME]; int used, is_dir, parent, size; char data[MAX_SIZE]; } File;
extern File files[MAX_FILES];
void fs_init(void);
int fs_lookup(int cwd, const char *path);
int fs_make(int cwd, const char *path, int is_dir);
int fs_remove(int node);
int fs_move(int node, int cwd, const char *path);
int fs_write(int node, const char *data, int len);
int fs_append(int node, const char *data, int len);
int fs_child(int dir, int n);                    /* n-th entry, or -1 */
int fs_count(int dir);
void fs_path(int node, char *out, int cap);

/* persistence on the primary ATA disk */
int disk_load(void);
int disk_save(void);

/* windows: one per app */
enum { A_FILES, A_TERM, A_EDIT, A_CALC, A_PAINT, A_CLOCK, A_SYS, A_SET, A_SNAKE, A_MINES, A_2048, A_HELP, A_WEB, A_NET, A_TODO, A_PIANO, A_DEV, A_WIFI, A_AI, A_STUDIO, APP_COUNT };
typedef struct {
    const char *title, *icon;
    uint32_t color;
    int w, h;
    void (*open)(void);
    void (*draw)(int x, int y, int w, int h);
    void (*key)(int k);
    void (*click)(int x, int y, int button);     /* relative to client area */
    void (*drag)(int x, int y);
    int (*tick)(void);                           /* non-zero: redraw */
} App;
extern const App app_files, app_term, app_edit, app_calc, app_paint, app_clock,
                 app_sys, app_set, app_snake, app_mines, app_2048, app_help,
                 app_web, app_net, app_todo, app_piano, app_dev, app_wifi, app_ai, app_studio;

typedef struct { uint32_t desk1, desk2, win, text, dim, accent, bar; const char *name; } Theme;
extern const Theme themes[];
extern int theme_id;
#define THEME_COUNT 4
#define T (themes[theme_id])

void gui_init(void);
void gui_step(void);
void gui_open(int app);
void gui_toast(const char *msg);
void gui_redraw(void);
void gui_minimize(int app);
void gui_origin(int app, int *x, int *y);         /* top left corner of its window */
int gui_active(void);                           /* app with the focus, or -1 */
int gui_key(int k);
int gui_is_open(int app);
void gui_close(int app);
void gui_click(int x, int y);
uint32_t fb_peek(int x, int y);
void shell_exec(const char *cmd, char *out, int cap);
int shell_app(const char *name);
const char *app_label(int i), *term_last(void);
void ai_report(const char *msg);                  /* a line in the assistant log */
int browser_text(char *out, int cap);           /* 0 while the page is loading */
int ai_busy(void);
void ai_stop(void);
void ai_poll(void);
void ai_work(void);
int ai_thinking(void);
void ai_init(const void *model, uint32_t size, void *arena, uint32_t arena_size);
void editor_load(int node);
const char *ai_ask_studio(const char *request);   /* 0 = started */
void studio_insert(const char *line), studio_done(const char *why);
int batch_node(int n), batch_run(const char *name), auto_start(const char *s);
int auto_busy(void), auto_type(const char *text);
void auto_stop(void), auto_set_loop(int on);
void batch_icon(int node, int x, int y), batch_seed(void), auto_poll(void), shell_line(const char *s);
void demo_start(void), demo_restart(void);
int ai_autonomous(void);
void ai_set_auto(int on);
int draw_request(const char *text, char *msg, int cap), draw_busy(void), agent_poll(void);
int timer_add(int secs, int repeat, const char *script);
void timer_list(char *out, int cap), agent_stop(void);
int assist(const char *in, int allowed, char *msg, int cap);
void agent_snapshot(void);
int calc_eval(const char *s, const int *vars, int *err);
#endif
