#include <stdint.h>

#include "ooos/module_smoke_protocol.h"

namespace {

constexpr uint64_t kSend = 2;
constexpr uint64_t kReceive = 3;
constexpr uint64_t kExit = 7;
constexpr uint64_t kCreateEndpoint = 8;
constexpr uint64_t kOpenSendHandle = 9;
constexpr uint8_t kDiscoveryVersion = 1;
constexpr uint8_t kDiscoveryRegister = 2;
constexpr uint32_t kDiscoveryRequestId = 0x534d4f4bu;

uint64_t Call(uint64_t number, uint64_t first = 0, uint64_t second = 0,
              uint64_t third = 0, uint64_t fourth = 0) {
  register uint64_t r10 __asm__("r10") = fourth;
  __asm__ volatile("int $0x80"
                   : "+a"(number)
                   : "D"(first), "S"(second), "d"(third), "r"(r10)
                   : "memory");
  return number;
}

void Write32(uint8_t* bytes, uint32_t value) {
  ooos::module::WriteLittleEndian32(bytes, value);
}

uint32_t Read32(const uint8_t* bytes) {
  return ooos::module::ReadLittleEndian32(bytes);
}

[[noreturn]] void Fail() {
  for (;;) __asm__ volatile("ud2");
}

[[noreturn]] void Exit() {
  (void)Call(kExit);
  for (;;) __asm__ volatile("pause");
}

}  // namespace

extern "C" [[noreturn]] void ooos_module_main(const uint8_t* startup_info) {
  if (startup_info == nullptr || Read32(startup_info) != 2) Fail();
  const uint32_t discovery_endpoint = Read32(startup_info + 8);
  if (discovery_endpoint == 0) Fail();

  uint32_t discovery_send = 0;
  uint32_t service_receive = 0;
  uint32_t service_endpoint = 0;
  uint32_t reply_receive = 0;
  uint32_t reply_endpoint = 0;
  if (Call(kOpenSendHandle, discovery_endpoint,
           reinterpret_cast<uint64_t>(&discovery_send)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&service_receive),
           reinterpret_cast<uint64_t>(&service_endpoint)) != 0 ||
      Call(kCreateEndpoint, 1, reinterpret_cast<uint64_t>(&reply_receive),
           reinterpret_cast<uint64_t>(&reply_endpoint)) != 0) {
    Fail();
  }

  constexpr char kServiceName[] = "module-smoke";
  constexpr uint32_t kServiceNameLength = sizeof(kServiceName) - 1;
  uint8_t request[15 + kServiceNameLength]{};
  request[0] = kDiscoveryVersion;
  Write32(request + 1, kDiscoveryRequestId);
  request[5] = kDiscoveryRegister;
  Write32(request + 6, reply_endpoint);
  Write32(request + 10, service_endpoint);
  request[14] = kServiceNameLength;
  for (uint32_t index = 0; index < kServiceNameLength; ++index)
    request[15 + index] = static_cast<uint8_t>(kServiceName[index]);
  if (Call(kSend, discovery_send, reinterpret_cast<uint64_t>(request),
           sizeof(request)) != 0) {
    Fail();
  }

  uint8_t reply[10]{};
  uint32_t reply_length = 0;
  if (Call(kReceive, reply_receive, reinterpret_cast<uint64_t>(reply),
           sizeof(reply), reinterpret_cast<uint64_t>(&reply_length)) != 0 ||
      reply_length != sizeof(reply) || reply[0] != kDiscoveryVersion ||
      Read32(reply + 1) != kDiscoveryRequestId || reply[5] != 0 ||
      Read32(reply + 6) != service_endpoint) {
    Fail();
  }

  uint8_t echo_request[64]{};
  uint32_t echo_request_length = 0;
  if (Call(kReceive, service_receive, reinterpret_cast<uint64_t>(echo_request),
           sizeof(echo_request),
           reinterpret_cast<uint64_t>(&echo_request_length)) != 0 ||
      echo_request_length < ooos::module::kEchoRequestHeaderBytes) {
    Fail();
  }
  ooos::module::EchoRequestView decoded_request{};
  if (!ooos::module::DecodeEchoRequest(echo_request, echo_request_length,
                                       &decoded_request)) {
    Fail();
  }
  uint32_t reply_send = 0;
  if (Call(kOpenSendHandle, decoded_request.reply_endpoint,
           reinterpret_cast<uint64_t>(&reply_send)) != 0) {
    Fail();
  }
  uint8_t echo_reply[ooos::module::kEchoReplyHeaderBytes +
                     ooos::module::kEchoMaximumPayloadBytes]{};
  uint32_t echo_reply_length = 0;
  if (!ooos::module::EncodeEchoReply(
          decoded_request.payload, decoded_request.payload_length, echo_reply,
          sizeof(echo_reply), &echo_reply_length)) {
    Fail();
  }
  if (Call(kSend, reply_send, reinterpret_cast<uint64_t>(echo_reply),
           echo_reply_length) != 0) {
    Fail();
  }
  Exit();
}
