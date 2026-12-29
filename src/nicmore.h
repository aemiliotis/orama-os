#ifndef NICMORE_H
#define NICMORE_H
#include "pci.h"
int nicmore_init(uint8_t *mac), nicmore_recv(void *f, int cap), nicmore_link(void), nicmore_known(const PciDev *d);
void nicmore_send(const void *f, int n);
#endif
