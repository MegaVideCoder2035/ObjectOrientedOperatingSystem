#ifndef OOOS_USERSPACE_UNISTD_H_
#define OOOS_USERSPACE_UNISTD_H_

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef long ssize_t;
typedef long off_t;

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

int close(int descriptor);
int unlink(const char* path);
int rmdir(const char* path);
ssize_t read(int descriptor, void* buffer, size_t count);
ssize_t write(int descriptor, const void* buffer, size_t count);
ssize_t pread(int descriptor, void* buffer, size_t count, off_t offset);
ssize_t pwrite(int descriptor, const void* buffer, size_t count, off_t offset);
off_t lseek(int descriptor, off_t offset, int whence);

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_UNISTD_H_
