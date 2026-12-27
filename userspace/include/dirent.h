#ifndef OOOS_USERSPACE_DIRENT_H_
#define OOOS_USERSPACE_DIRENT_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct ooos_DIR DIR;

struct dirent {
  uint64_t d_ino;
  uint64_t d_size;
  uint8_t d_type;
  char d_name[32];
};

#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8

DIR* opendir(const char* path);
struct dirent* readdir(DIR* directory);
int closedir(DIR* directory);
void rewinddir(DIR* directory);

#ifdef __cplusplus
}
#endif

#endif  // OOOS_USERSPACE_DIRENT_H_
