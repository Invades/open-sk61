#include "hid.hpp"
#include "isp.hpp"

#include <stdexcept>

namespace sk61 {

std::vector<HidDeviceInfo> enumerate_hid(std::uint16_t, std::uint16_t) {
    throw std::runtime_error("Live USB HID access is implemented for Windows, Linux, and macOS.");
}

std::unique_ptr<HidDevice> open_hid_rw(const std::string&) {
    throw std::runtime_error("Live USB HID access is implemented for Windows, Linux, and macOS.");
}

IspState isp_state() {
    return IspState::absent;
}

std::unique_ptr<IspDevice> open_isp() {
    throw std::runtime_error("ISP access is implemented for Windows, Linux, and macOS.");
}

}  // namespace sk61
