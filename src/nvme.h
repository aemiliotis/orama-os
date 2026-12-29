#include <stdint.h>
int nvme_init(void), nvme_read(int, uint32_t, void *), nvme_write(int, uint32_t, const void *), nvme_flush(int);
