/* Phrase -> batch script. A small neural intent model picks what each part of the phrase wants;
   plain rules fill in the details and write one "#> why" line before each step. */
#ifndef PLANNER_H
#define PLANNER_H
/* 1 = every part understood (script filled), 0 = not sure (script empty).
   risky: the script changes or deletes something, so a person should read it first.
   never: the script restarts or powers off; it must not start by itself. */
int planner_plan(const char *phrase, char *script, int cap, int *risky, int *never);
const char *planner_miss(void);      /* the step of the last phrase that was not understood */
#endif
