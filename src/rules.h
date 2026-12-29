/* Strict phrase patterns, tried before the neural intent model. A pattern must cover the whole step. */
#ifndef RULES_H
#define RULES_H
typedef struct { char file[96], dir[96]; int last_is_dir; } Ctx;   /* what "it" and "there" mean */
/* one step -> script lines appended to d. 1 = done, 0 = no pattern fits, -1 = fits but cannot be done */
int rules_step(const char *part, Ctx *c, char *d, int cap, int *risky, int *never);
int rules_command(char *d, int cap, const char *cmd);          /* one terminal command as script lines */
/* the trained reasoner (src/reason.c): same results as rules_step */
int reason_step(const char *part, Ctx *c, char *d, int cap, int *risky, int *never);
void rules_remember(Ctx *c, const char *new_lines);                 /* note the paths a step used */
const char *planner_app(const char *word);                          /* "calculator" -> "calc", else 0 */
#endif
