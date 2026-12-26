#ifndef OOOS_USERSPACE_STDLIB_H_
#define OOOS_USERSPACE_STDLIB_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void* malloc(size_t size);
void* calloc(size_t count, size_t size);
void* realloc(void* memory, size_t size);
void free(void* memory);
void qsort(void* base, size_t count, size_t size,
           int (*compare)(const void*, const void*));
void* bsearch(const void* key, const void* base, size_t count, size_t size,
              int (*compare)(const void*, const void*));

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_STDLIB_H_
