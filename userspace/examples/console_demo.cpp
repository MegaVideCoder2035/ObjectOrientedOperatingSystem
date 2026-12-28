#include <stddef.h>

#include "ooos/sleep.h"
#include "stdio.h"

extern "C" int main(int, char**) {
  constexpr char message[] = "Hello from an OOOS program on virtio-blk!\n";
  const int written = printf("%s", message);
  if (written != static_cast<int>(sizeof(message) - 1)) return 1;
  return ooos::userspace::SleepForMilliseconds(3000) ? 0 : 1;
}
