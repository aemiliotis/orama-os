/* Loom Atom (textilelabs) – 22k-param binary tool gate: <tool> vs <none>. */
#ifndef LOOM_ATOM_H
#define LOOM_ATOM_H
#include <stdint.h>
const char *atom_load(const void *blob, uint32_t size);   /* 0 = ok */
int atom_ready(void);
/* 1 = needs a tool, 0 = no tool (chit-chat / no action), -1 = not loaded */
int atom_needs_tool(const char *message);
#endif
