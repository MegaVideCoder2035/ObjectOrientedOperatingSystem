#include <stdint.h>

#include "ooos/file_descriptor.h"
#include "ooos/stdio_runtime.h"
#include "ooos/terminal.h"
#include "ooos/user_startup.h"
#include "stdlib.h"

extern "C" int main(int argc, char** argv);

extern "C" {
char** environ = nullptr;

[[noreturn]] void _start(const uint8_t* startup_info) {
  ooos::userspace::UserStartupInfo decoded{};
  if (!ooos::userspace::DecodeUserStartupInfo(startup_info, &decoded)) abort();
  ooos::userspace::InitializeFileDescriptors(decoded.discovery_endpoint);
  ooos::userspace::InitializeTerminal(decoded.discovery_endpoint);
  ooos::userspace::InitializeStandardStreams();
  environ = decoded.environment;
  exit(main(decoded.argc, decoded.argv));
}
}
