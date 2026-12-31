#include "stock.hpp"

#include <algorithm>
#include <string>

namespace sk61 {
namespace {

constexpr std::size_t kHeaderAddr = 0x2800;
constexpr std::size_t kFinalAddr  = 0x2820;
constexpr std::size_t kModelAddr  = 0x2900;
constexpr std::size_t kMarkerAddr = 0xFFFC;
constexpr std::size_t kIspBlock   = 64;

template <std::size_t N>
void copy_record(const std::vector<std::uint8_t>& flash, std::size_t addr, std::array<std::uint8_t, N>& out) {
    std::copy_n(flash.begin() + static_cast<std::ptrdiff_t>(addr), N, out.begin());
}

}  // namespace

std::vector<std::uint8_t> read_main_flash(IspDevice& dev, std::uint32_t timeout_ms) {
    std::vector<std::uint8_t> flash;
    flash.reserve(kFlashSize);
    for (std::size_t addr = 0; addr < kFlashSize; addr += kIspBlock) {
        // Flash read: opcode 0x2A, 32-bit address and 16-bit length (big-endian)
        const std::uint8_t request[10] = {
            0x2A, 0x00, 0x00,
            0x00, 0x00, static_cast<std::uint8_t>(addr >> 8), static_cast<std::uint8_t>(addr & 0xFFu),
            0x00, kIspBlock,
            0x00,
        };
        dev.write(request, sizeof(request), timeout_ms);
        const auto data = dev.read(kIspBlock, timeout_ms);
        if (data.size() != kIspBlock) {
            throw ProtocolError("Flash read stopped at address " + std::to_string(addr) +
                                "; the chip may be read-protected");
        }
        const auto status = dev.read(kIspBlock, timeout_ms);
        if (status.size() != 1 || status[0] != 0) {
            throw ProtocolError("Flash read rejected at address " + std::to_string(addr) +
                                "; the chip may be read-protected");
        }
        flash.insert(flash.end(), data.begin(), data.end());
    }
    return flash;
}

StockImage parse_stock_dump(const std::vector<std::uint8_t>& flash) {
    if (flash.size() != kFlashSize) {
        throw ProtocolError("Not a stock dump: expected 65536 bytes, got " + std::to_string(flash.size()));
    }
    static constexpr std::uint8_t kMarker[4] = {0x55, 0xAA, 0x33, 0xCC};
    if (!std::equal(std::begin(kMarker), std::end(kMarker), flash.begin() + kMarkerAddr)) {
        throw ProtocolError("Not a stock dump: boot marker missing");
    }

    StockImage img;
    copy_record(flash, kHeaderAddr, img.header);
    copy_record(flash, kFinalAddr, img.final_record);
    copy_record(flash, kModelAddr, img.model);

    const auto hc = verify_header(img.header.data(), img.header.size());
    if (!hc.valid || hc.payload_len == 0 || hc.payload_len > kMaxAppSize) {
        throw ProtocolError("Dump is damaged: invalid firmware header");
    }
    const auto start = flash.begin() + kAppEntry;
    img.payload.assign(start, start + hc.payload_len);
    if (crc16(img.payload) != hc.payload_crc) {
        throw ProtocolError("Dump is damaged: firmware CRC mismatch");
    }
    if (!model_record_valid(img.model)) {
        throw ProtocolError("Dump is damaged: invalid model record");
    }

    // idVendor/idProduct 1EA7:0907 from the USB device descriptor
    static constexpr std::uint8_t kStockUsbId[4] = {0xA7, 0x1E, 0x07, 0x09};
    if (std::search(img.payload.begin(), img.payload.end(), std::begin(kStockUsbId), std::end(kStockUsbId)) ==
        img.payload.end()) {
        throw ProtocolError("This is not stock firmware (USB ID 1EA7:0907 not found)");
    }
    return img;
}

}  // namespace sk61
