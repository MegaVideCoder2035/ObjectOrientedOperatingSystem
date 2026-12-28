#ifndef OOOS_MODULE_VGA_TEXT_PROTOCOL_H_
#define OOOS_MODULE_VGA_TEXT_PROTOCOL_H_

#include <stdint.h>

namespace ooos::module {

constexpr char kVgaTextServiceName[] = "vga-text";
constexpr uint32_t kVgaTextServiceNameBytes = sizeof(kVgaTextServiceName) - 1;
constexpr uint8_t kVgaTextProtocolVersion = 1;
constexpr uint32_t kVgaTextRequestHeaderBytes = 10;
constexpr uint32_t kVgaTextCommandHeaderBytes = 14;
constexpr uint32_t kVgaTextReplyBytes = 6;
constexpr uint16_t kVgaTextColumns = 80;
constexpr uint16_t kVgaTextRows = 25;
constexpr uint8_t kVgaTextMode80x25 = 3;
constexpr uint16_t kVgaTextMaximumCells = 80;
constexpr uint32_t kVgaTextMaximumRequestBytes =
    kVgaTextCommandHeaderBytes + kVgaTextMaximumCells * sizeof(uint16_t);

enum class VgaTextOperation : uint8_t {
  kWriteCells = 1,
  kSetCursor = 2,
  kSetMode = 3,
};
enum class VgaTextStatus : uint8_t {
  kOk = 0,
  kInvalidRequest = 1,
  kPermissionDenied = 2,
  kDeviceUnavailable = 3,
};

struct VgaTextRequest {
  uint32_t request_id;
  VgaTextOperation operation;
  uint32_t reply_endpoint;
  uint16_t row;
  uint16_t column;
  uint16_t cell_count;
  const uint8_t* cell_bytes;
  bool cursor_visible;
  uint8_t mode;
};

struct VgaTextReply {
  uint32_t request_id;
  VgaTextStatus status;
};

bool EncodeVgaTextWriteRequest(uint32_t request_id, uint32_t reply_endpoint,
                               uint16_t row, uint16_t column,
                               uint16_t cell_count,
                               const uint8_t* cell_bytes, uint8_t* output,
                               uint32_t capacity, uint32_t* length);
bool EncodeVgaTextCursorRequest(uint32_t request_id, uint32_t reply_endpoint,
                                uint16_t row, uint16_t column, bool visible,
                                uint8_t* output, uint32_t capacity,
                                uint32_t* length);
bool EncodeVgaTextModeRequest(uint32_t request_id, uint32_t reply_endpoint,
                              uint8_t mode, uint8_t* output,
                              uint32_t capacity, uint32_t* length);
bool DecodeVgaTextRequest(const uint8_t* input, uint32_t length,
                          VgaTextRequest* request);
bool EncodeVgaTextReply(const VgaTextReply& reply, uint8_t* output,
                        uint32_t capacity, uint32_t* length);
bool DecodeVgaTextReply(const uint8_t* input, uint32_t length,
                        VgaTextReply* reply);

}  // namespace ooos::module

#endif  // OOOS_MODULE_VGA_TEXT_PROTOCOL_H_
