/* Cactus Needle v1 (26M tool-calling encoder-decoder) inference. One query in, a JSON list of calls out. */
#ifndef NEEDLE_H
#define NEEDLE_H
#include <stdint.h>
const char *needle_load(const void *blob, uint32_t size, void *arena, uint32_t arena_size);  /* 0 = ok */
const char *needle_cache_tools(const char *tools); /* tokenize+embed tools once (prefix cache) */
const char *needle_begin(const char *query, const char *tools);   /* 0 = ok */
int needle_step(void);                 /* a slice of work; 1 when the answer is complete */
const char *needle_output(void);
int needle_progress(void);             /* 0..100 while reading */
int needle_stage(void);                /* 0=encode 1=cross 2=decode */
int needle_encode(const char *text, int *out, int cap);
#endif
