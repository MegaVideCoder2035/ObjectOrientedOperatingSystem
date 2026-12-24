#include "ooos/erofs_boot_image.h"

namespace ooos {

// Defined by the generated assembly that includes build/kernel/boot.erofs.
extern "C" const uint8_t kBootErofsImageStart[];
extern "C" const uint8_t kBootErofsImageEnd[];

const uint8_t* BootErofsImageData() { return kBootErofsImageStart; }

uint32_t BootErofsImageSize() {
  return static_cast<uint32_t>(kBootErofsImageEnd - kBootErofsImageStart);
}

}  // namespace ooos
