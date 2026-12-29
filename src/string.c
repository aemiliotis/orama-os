#include "os.h"
void *memset(void *d, int c, size_t n) { unsigned char *p = d; while (n--) *p++ = c; return d; }
void *memcpy(void *d, const void *s, size_t n) { unsigned char *a = d; const unsigned char *b = s; while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n) {
    unsigned char *a = d; const unsigned char *b = s;
    if (a < b) while (n--) *a++ = *b++;
    else while (n--) a[n] = b[n];
    return d;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) {
    while (n && *a && *a == *b) { a++; b++; n--; }
    return n ? (unsigned char)*a - (unsigned char)*b : 0;
}
void scopy(char *d, const char *s, int cap) { int i = 0; while (i < cap - 1 && s[i]) { d[i] = s[i]; i++; } d[i] = 0; }
void sadd(char *d, const char *s, int cap) { int n = strlen(d); if (n < cap) scopy(d + n, s, cap - n); }
void itoa(int v, char *out) {
    char t[12]; int i = 0, j = 0; unsigned u = v;
    if (v < 0) { out[j++] = '-'; u = 0u - u; }
    do { t[i++] = '0' + u % 10; u /= 10; } while (u);
    while (i) out[j++] = t[--i];
    out[j] = 0;
}
void saddn(char *d, int v, int cap) { char b[12]; itoa(v, b); sadd(d, b, cap); }
char *contains(const char *h, const char *n) {
    for (; *h; h++) if (!strncmp(h, n, strlen(n))) return (char *)h;
    return 0;
}
