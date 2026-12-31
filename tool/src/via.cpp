#include "via.hpp"

#include <cstring>
#include <stdexcept>

namespace sk61 {

std::string find_via_path() {
    const auto devs = enumerate_hid(kOpenViaVid, kOpenViaPid);
    for (const auto& d : devs) {
        if (d.usage_page == kViaUsagePage && d.usage == kViaUsage) {
            return d.path;
        }
    }
    throw std::runtime_error("VIA Raw HID interface (1209:6159 FF60:0061) not found");
}

std::array<std::uint8_t, 32> via_exchange(
    HidDevice& dev,
    const std::vector<std::uint8_t>& payload,
    std::uint32_t timeout_ms) {
    if (payload.size() > 32) {
        throw std::runtime_error("VIA payload exceeds 32 bytes");
    }
    std::array<std::uint8_t, 33> tx{};
    tx[0] = 0x00;  // Report ID 0
    if (!payload.empty()) {
        std::memcpy(&tx[1], payload.data(), payload.size());
    }
    const std::size_t written = dev.write(tx.data(), tx.size(), timeout_ms);
    if (written != tx.size()) {
        throw std::runtime_error("Short VIA Raw HID write");
    }
    const auto rx = dev.read(33, timeout_ms);
    if (rx.size() != 33 || rx[0] != 0) {
        throw std::runtime_error("Malformed VIA Raw HID reply");
    }
    std::array<std::uint8_t, 32> out{};
    std::memcpy(out.data(), &rx[1], out.size());
    return out;
}

ViaInfo via_get_info(std::uint32_t timeout_ms) {
    ViaInfo res{};
    res.via_path = find_via_path();
    auto dev = open_hid_rw(res.via_path);

    const auto proto  = via_exchange(*dev, {0x01}, timeout_ms);
    const auto uptime = via_exchange(*dev, {0x02, 0x01}, timeout_ms);
    const auto fwver  = via_exchange(*dev, {0x02, 0x04}, timeout_ms);
    const auto layers = via_exchange(*dev, {0x11}, timeout_ms);

    res.protocol_version = static_cast<std::uint16_t>((proto[1] << 8) | proto[2]);
    res.uptime_ms =
        (static_cast<std::uint32_t>(uptime[2]) << 24) |
        (static_cast<std::uint32_t>(uptime[3]) << 16) |
        (static_cast<std::uint32_t>(uptime[4]) << 8) |
        static_cast<std::uint32_t>(uptime[5]);
    std::memcpy(res.firmware_version.data(), &fwver[2], 4);
    res.layer_count = layers[1];
    return res;
}

std::optional<ModelRecord> via_read_model_record(HidDevice& dev, std::uint32_t timeout_ms) {
    const auto reply = via_exchange(dev, {0x02, 0x80}, timeout_ms);  // VIA_VALUE_MODEL_RECORD
    if (reply[0] != 0x02 || reply[1] != 0x80) return std::nullopt;
    ModelRecord rec{};
    std::memcpy(rec.data(), &reply[2], rec.size());
    if (!model_record_valid(rec)) return std::nullopt;
    return rec;
}

void via_jump_bootloader(std::uint32_t timeout_ms) {
    const std::string path = find_via_path();
    auto dev = open_hid_rw(path);
    std::array<std::uint8_t, 33> tx{};
    tx[0] = 0x00;
    tx[1] = 0x0B;  // VIA_ID_BOOTLOADER_JUMP
    dev->write(tx.data(), tx.size(), timeout_ms);
}

}  // namespace sk61
