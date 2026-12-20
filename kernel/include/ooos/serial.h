#ifndef OOOS_KERNEL_SERIAL_H_
#define OOOS_KERNEL_SERIAL_H_

namespace ooos {

void InitializeSerial();
void WriteSerial(const char* message);
void WriteSerialLine(const char* message);

}  // namespace ooos

#endif  // OOOS_KERNEL_SERIAL_H_
