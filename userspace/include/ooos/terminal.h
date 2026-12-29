#ifndef OOOS_USERSPACE_TERMINAL_H_
#define OOOS_USERSPACE_TERMINAL_H_

#include <stddef.h>
#include <stdint.h>

namespace ooos::userspace {

void InitializeTerminal(uint32_t discovery_endpoint);
long TerminalWrite(const void* buffer, size_t count);
long TerminalRead(void* buffer, size_t count);
int TerminalClear();

}  // namespace ooos::userspace

#endif  // OOOS_USERSPACE_TERMINAL_H_
