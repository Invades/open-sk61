#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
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

inline constexpr std::uint16_t kCdbootVid   = 0x1EA7;
inline constexpr std::uint16_t kCdbootPid   = 0x0905;
inline constexpr std::uint16_t kStockAppPid = 0x0907;
inline constexpr std::uint16_t kOpenViaVid  = 0x1209;
inline constexpr std::uint16_t kOpenViaPid  = 0x6159;

class ProtocolError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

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
std::array<std::uint8_t, kModelSize> default_model_record();

std::array<std::uint8_t, kHeaderSize> build_header(
    const std::vector<std::uint8_t>& payload,
    const std::array<std::uint8_t, kHeaderSize>& tmpl = default_header_template());

HeaderCheck verify_header(const std::uint8_t* header, std::size_t len);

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
    const std::array<std::uint8_t, kHeaderSize>* header_override = nullptr,
    const std::array<std::uint8_t, kFinalSize>& final_record = default_final_record(),
    const std::array<std::uint8_t, kModelSize>& model_record = default_model_record());

}  // namespace sk61
