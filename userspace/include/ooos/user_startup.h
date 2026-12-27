#ifndef OOOS_USERSPACE_USER_STARTUP_H_
#define OOOS_USERSPACE_USER_STARTUP_H_

#include <stdint.h>

namespace ooos::userspace {

struct UserStartupInfo {
  int argc;
  char** argv;
  char** environment;
};

// Decodes kernel-written startup-info versions 2-4. The returned vectors and
// strings point into the caller's startup block and remain valid for process
// lifetime.
bool DecodeUserStartupInfo(const uint8_t* startup, UserStartupInfo* output);

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_USER_STARTUP_H_
