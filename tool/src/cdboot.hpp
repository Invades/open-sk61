#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace sk61 {

inline constexpr std::size_t kHeaderSize  = 32;
inline constexpr std::size_t kFinalSize   = 56;
inline constexpr std::size_t kModelSize   = 8;
inline constexpr std::size_t kAppEntry    = 0x2A00;
inline constexpr std::size_t kAppLimit    = 0xFC00;
inline constexpr std::size_t kMaxAppSize  = kAppLimit - kAppEntry;  // 53,760 bytes
inline constexpr std::uint32_t kAppMagic  = 0x42497631u;            // "1vIB" LE
inline constexpr std::size_t kChunkMax    = 56;

// Boards whose wiring the firmware knows (firmware/src/board.c). Other SK61 variants
// share the MCU and name but can use different pins and LED drivers.
inline constexpr std::array<std::uint32_t, 3> kSupportedModelIds = {
    656801884u,  // SK61 RGB, stock firmware ID 0x90219022
    656801878u,  // SK61 RGB (also sold as Asceny 60%), stock firmware ID 0x90219021
    655491117u,  // SK61/GK61 RGB, stock firmware ID 0x02104601
};

inline constexpr std::uint16_t kCdbootVid   = 0x1EA7;
inline constexpr std::uint16_t kCdbootPid   = 0x0905;
inline constexpr std::uint16_t kStockAppPid = 0x0907;
inline constexpr std::uint16_t kOpenViaVid  = 0x1209;
inline constexpr std::uint16_t kOpenViaPid  = 0x6159;

class ProtocolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// CDBoot answered with a well-formed reply whose status is not "OK".
class RejectedError : public ProtocolError {
public:
    using ProtocolError::ProtocolError;
};

// Model ID (LE32), FF FF, CRC-16 of the first 6 bytes.
using ModelRecord = std::array<std::uint8_t, kModelSize>;

struct HeaderCheck {
    bool valid = false;
    std::uint32_t payload_len = 0;
    std::uint32_t payload_crc = 0;
};

struct NamedPacket {
    std::string label;
    std::array<std::uint8_t, 64> data{};
};

std::uint16_t crc16(const std::uint8_t* data, std::size_t len);
std::uint16_t crc16(const std::vector<std::uint8_t>& data);

std::uint16_t read_le16(const std::uint8_t* p);
std::uint32_t read_le32(const std::uint8_t* p);
void write_le16(std::uint8_t* p, std::uint16_t v);
void write_le32(std::uint8_t* p, std::uint32_t v);

std::string hex_encode(const std::uint8_t* data, std::size_t len);

std::array<std::uint8_t, kHeaderSize> default_header_template();
std::array<std::uint8_t, kFinalSize> default_final_record();

ModelRecord make_model_record(std::uint32_t model_id);
bool model_record_valid(const ModelRecord& record);
bool model_supported(std::uint32_t model_id);

// Picks the record to write back after the header erase. A valid stored record is
// always kept as is; `requested` only confirms an unsupported ID or replaces a
// missing record. Throws if the flash must not proceed.
ModelRecord choose_model_record(
    const std::optional<ModelRecord>& stored,
    std::optional<std::uint32_t> requested);

std::array<std::uint8_t, kHeaderSize> build_header(
    const std::vector<std::uint8_t>& payload,
    const std::array<std::uint8_t, kHeaderSize>& tmpl = default_header_template());

HeaderCheck verify_header(const std::uint8_t* header, std::size_t len);
// A valid header that was not written by build_header() with the default template.
bool is_stock_header(const std::uint8_t* header, std::size_t len);

std::array<std::uint8_t, 64> make_packet(
    std::uint8_t cmd,
    std::uint8_t subcmd,
    std::uint8_t p2 = 0,
    std::uint8_t p3 = 0,
    std::uint8_t p4 = 0,
    std::uint8_t p5 = 0,
    const std::uint8_t* payload = nullptr,
    std::size_t payload_len = 0);

std::array<std::uint8_t, 56> parse_cdboot_reply(
    const std::array<std::uint8_t, 64>& pkt,
    std::uint8_t cmd,
    std::uint8_t subcmd);

std::vector<NamedPacket> build_update_sequence(
    const std::vector<std::uint8_t>& payload,
    const ModelRecord& model_record,
    const std::array<std::uint8_t, kHeaderSize>* header_override = nullptr,
    const std::array<std::uint8_t, kFinalSize>& final_record = default_final_record());

}  // namespace sk61
