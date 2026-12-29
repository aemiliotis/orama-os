/* TACT – 7.4M ternary encoder-decoder function-calling model */
#ifndef TACT_H
#define TACT_H
#include <stdint.h>
const char *tact_load(const void *blob, uint32_t size, void *arena, uint32_t arena_size);
int tact_ready(void);
int tact_bind(const char *tools_text);
int tact_run(const char *request, char *out, int out_cap);
int tact_progress(void);
void tact_set_yield(void (*fn)(void));
void tact_cancel(void);
#endif
