/* Did a step really happen? Looks at the desktop and the files themselves, not at pixels. */
#ifndef VERIFY_H
#define VERIFY_H
void verify_begin(const char *step);     /* script lines of one step, up to the next "#> " or the end */
void verify_command(const char *cmd);    /* the same for a single terminal command */
const char *verify_end(void);            /* 0 = done as wanted, else what is wrong */
void screen_state(char *out, int cap);   /* focus, open windows, last terminal line */
#endif
