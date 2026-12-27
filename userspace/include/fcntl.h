#ifndef OOOS_USERSPACE_FCNTL_H_
#define OOOS_USERSPACE_FCNTL_H_

#ifdef __cplusplus
extern "C" {
#endif

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 0x40
#define O_EXCL 0x80
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define O_ACCMODE 3

int open(const char* path, int flags, ...);

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_FCNTL_H_
