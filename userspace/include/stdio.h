#ifndef OOOS_USERSPACE_STDIO_H_
#define OOOS_USERSPACE_STDIO_H_

#include <stddef.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

int snprintf(char* buffer, size_t size, const char* format, ...);
int vsnprintf(char* buffer, size_t size, const char* format, va_list arguments);

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_STDIO_H_
