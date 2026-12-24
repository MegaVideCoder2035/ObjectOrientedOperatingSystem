#include <stdint.h>

extern "C" uint64_t ooos_module_main(const uint8_t* startup_info) {
  return startup_info == nullptr ? 1 : 0;
}
