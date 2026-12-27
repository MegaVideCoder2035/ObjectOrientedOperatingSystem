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
char* getenv(const char* name);
long strtol(const char* string, char** end, int base);
unsigned long strtoul(const char* string, char** end, int base);
int atoi(const char* string);
int abs(int value);
long labs(long value);
void exit(int status) __attribute__((noreturn));
void _Exit(int status) __attribute__((noreturn));
void abort(void) __attribute__((noreturn));
void qsort(void* base, size_t count, size_t size,
           int (*compare)(const void*, const void*));
void* bsearch(const void* key, const void* base, size_t count, size_t size,
              int (*compare)(const void*, const void*));

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_STDLIB_H_
