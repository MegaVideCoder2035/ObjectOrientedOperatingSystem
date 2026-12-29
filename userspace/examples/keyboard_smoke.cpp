#include <string.h>
#include <stdint.h>

#include "stdio.h"

extern "C" int main(int, char**) {
  char input[16]{};
  if (fgets(input, sizeof(input), stdin) == nullptr) return 1;
  if (strcmp(input, "keys\n") == 0) return 0;
  uint32_t signature = 0;
  for (uint32_t index = 0; index < 4; ++index)
    signature = (signature << 8) | static_cast<uint8_t>(input[index]);
  return static_cast<int>(signature == 0 ? 3 : signature);
}
