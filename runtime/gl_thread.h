#pragma once
#include <stddef.h>

void fam_glt_start(void);

// Game thread only. Callbacks use the driver's GLES entry points directly.
// call waits for the result, so arg can point into the caller's stack.
int fam_glt_call(int (*run)(void *), void *arg);
// post takes a snapshot of the supplied bytes and returns immediately.
void fam_glt_post(void (*run)(const void *), const void *data, size_t size);
