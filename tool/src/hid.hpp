#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sk61 {

struct HidDeviceInfo {
    std::string path;
    std::uint16_t vid = 0;
    std::uint16_t pid = 0;
    std::uint16_t device_version = 0;
    std::uint16_t usage = 0;
    std::uint16_t usage_page = 0;
    std::uint16_t input_length = 0;
    std::uint16_t output_length = 0;
    std::uint16_t feature_length = 0;
    std::string manufacturer;
    std::string product;
    std::string serial;
    std::string inspection_error;
};

class HidDevice {
public:
    virtual ~HidDevice() = default;
    virtual HidDeviceInfo inspect() const = 0;
    virtual std::size_t write(const std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms) = 0;
    virtual std::vector<std::uint8_t> read(std::size_t len, std::uint32_t timeout_ms) = 0;
};

std::vector<HidDeviceInfo> enumerate_hid(std::uint16_t vid, std::uint16_t pid);
std::unique_ptr<HidDevice> open_hid_rw(const std::string& path);

}  // namespace sk61
