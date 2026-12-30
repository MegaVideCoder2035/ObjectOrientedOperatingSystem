#ifndef OOOS_USERSPACE_ERRNO_H_
#define OOOS_USERSPACE_ERRNO_H_

#ifdef __cplusplus
extern "C" {
#endif

int* __ooos_errno_location(void);

#ifdef __cplusplus
}
#endif

#define errno (*__ooos_errno_location())

#define EINVAL 22
#define EEXIST 17
#define EFBIG 27
#define EMFILE 24
#define ENOSPC 28
#define EBADF 9
#define EACCES 13
#define EBUSY 16
#define EIO 5
#define EISDIR 21
#define ENOENT 2
#define ENOMEM 12
#define ENOTDIR 20
#define EOVERFLOW 75
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
#define EROFS 30
#define EAGAIN 11
#define ERANGE 34

#endif  // OOOS_USERSPACE_ERRNO_H_
