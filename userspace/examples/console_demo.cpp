#include <stddef.h>

#include "stdio.h"

extern "C" int main(int, char**) {
  constexpr char message[] = "Hello from an OOOS program on virtio-blk!\n";
  const int written = printf("%s", message);
  return written == static_cast<int>(sizeof(message) - 1) ? 0 : 1;
}
