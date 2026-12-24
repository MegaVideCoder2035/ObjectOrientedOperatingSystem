#ifndef OOOS_KERNEL_EROFS_BOOT_IMAGE_H_
#define OOOS_KERNEL_EROFS_BOOT_IMAGE_H_

#include <stdint.h>

namespace ooos {

// Bytes of the EROFS boot image packaged into the kernel by the build.
// The image is validated by ErofsImage before use.
const uint8_t* BootErofsImageData();
uint32_t BootErofsImageSize();

}  // namespace ooos

#endif  // OOOS_KERNEL_EROFS_BOOT_IMAGE_H_
