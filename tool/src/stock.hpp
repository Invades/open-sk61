#pragma once

#include "cdboot.hpp"
#include "isp.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace sk61 {

inline constexpr std::size_t kFlashSize = 0x10000;

// The parts of a full flash dump that CDBoot needs to put the stock firmware back.
struct StockImage {
    std::array<std::uint8_t, kHeaderSize> header{};
    std::array<std::uint8_t, kFinalSize> final_record{};
    ModelRecord model{};
    std::vector<std::uint8_t> payload;
};

// Reads the whole main flash through the mask-ROM ISP. Read-only.
std::vector<std::uint8_t> read_main_flash(IspDevice& dev, std::uint32_t timeout_ms);

// Throws unless `flash` is a complete, intact dump of stock firmware.
StockImage parse_stock_dump(const std::vector<std::uint8_t>& flash);

}  // namespace sk61
