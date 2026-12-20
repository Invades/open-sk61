#pragma once

#include "hid.hpp"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sk61 {

inline constexpr std::uint16_t kViaUsagePage = 0xFF60;
inline constexpr std::uint16_t kViaUsage     = 0x0061;

struct ViaInfo {
    std::string via_path;
    std::uint16_t protocol_version = 0;
    std::uint32_t uptime_ms = 0;
    std::array<std::uint8_t, 4> firmware_version{};
    std::uint8_t layer_count = 0;
};

std::string find_via_path();
std::array<std::uint8_t, 32> via_exchange(HidDevice& dev, const std::vector<std::uint8_t>& payload, std::uint32_t timeout_ms = 2000);
ViaInfo via_get_info(std::uint32_t timeout_ms = 2000);
void via_jump_bootloader(std::uint32_t timeout_ms = 2000);

}  // namespace sk61
