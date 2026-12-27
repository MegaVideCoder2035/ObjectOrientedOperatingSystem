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
#define ERANGE 34

#endif  // OOOS_USERSPACE_ERRNO_H_
