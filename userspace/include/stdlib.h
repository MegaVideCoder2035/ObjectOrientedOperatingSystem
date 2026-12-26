#ifndef OOOS_USERSPACE_STDLIB_H_
#define OOOS_USERSPACE_STDLIB_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void* malloc(size_t size);
void free(void* memory);

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_STDLIB_H_
