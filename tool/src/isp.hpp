#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace sk61 {

// Weltrend mask-ROM ISP personality: one vendor interface, bulk OUT 0x01 / IN 0x82.
inline constexpr std::uint16_t kIspVid   = 0x040B;
inline constexpr std::uint16_t kIspPid   = 0x6821;
inline constexpr std::uint8_t  kIspEpOut = 0x01;
inline constexpr std::uint8_t  kIspEpIn  = 0x82;

enum class IspState {
    absent,
    no_driver,  // Windows only: connected, but not bound to WinUSB
    ready,
};

class IspDevice {
public:
    virtual ~IspDevice() = default;
    virtual void write(const std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms) = 0;
    // Returns one bulk transfer of up to max_len bytes.
    virtual std::vector<std::uint8_t> read(std::size_t max_len, std::uint32_t timeout_ms) = 0;
};

IspState isp_state();
std::unique_ptr<IspDevice> open_isp();

}  // namespace sk61
