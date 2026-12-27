#ifndef OOOS_USERSPACE_SYS_STAT_H_
#define OOOS_USERSPACE_SYS_STAT_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t dev_t;
typedef uint64_t ino_t;
typedef uint64_t nlink_t;
typedef uint32_t mode_t;

/* Fixed-width source ABI. Unsupported ownership and timestamp fields are
 * intentionally absent; compatibility layers can project these identities
 * into their native metadata structures. */
struct stat {
  dev_t st_dev;
  ino_t st_ino;
  mode_t st_mode;
  nlink_t st_nlink;
  int64_t st_size;
  uint64_t st_revision;
};

#define S_IFMT 0170000
#define S_IFREG 0100000
#define S_IFDIR 0040000
#define S_ISREG(mode) (((mode) & S_IFMT) == S_IFREG)
#define S_ISDIR(mode) (((mode) & S_IFMT) == S_IFDIR)

int stat(const char* path, struct stat* information);
int fstat(int descriptor, struct stat* information);

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_SYS_STAT_H_
