#include <stdint.h>

#include "ooos/user_startup.h"
#include "stdlib.h"

extern "C" int main(int argc, char** argv);

extern "C" {
char** environ = nullptr;

[[noreturn]] void _start(const uint8_t* startup_info) {
  ooos::userspace::UserStartupInfo decoded{};
  if (!ooos::userspace::DecodeUserStartupInfo(startup_info, &decoded)) abort();
  environ = decoded.environment;
  exit(main(decoded.argc, decoded.argv));
}
}
