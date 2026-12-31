#include "isp.hpp"

#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace sk61 {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void throw_errno(const std::string& op) {
    throw std::system_error(errno, std::generic_category(), op);
}

std::string read_attr(const fs::path& path) {
    std::ifstream in(path);
    std::string value;
    in >> value;
    return value;
}

std::vector<std::string> find_nodes() {
    std::vector<std::string> nodes;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator("/sys/bus/usb/devices", ec)) {
        if (read_attr(entry.path() / "idVendor") != "040b" || read_attr(entry.path() / "idProduct") != "6821") continue;
        char node[48];
        std::snprintf(node, sizeof(node), "/dev/bus/usb/%03d/%03d",
                      std::stoi(read_attr(entry.path() / "busnum")),
                      std::stoi(read_attr(entry.path() / "devnum")));
        nodes.emplace_back(node);
    }
    return nodes;
}

class UsbfsIspDevice final : public IspDevice {
public:
    explicit UsbfsIspDevice(int fd) : fd_(fd) {}
    ~UsbfsIspDevice() override {
        if (claimed_) {
            unsigned int iface = 0;
            ::ioctl(fd_, USBDEVFS_RELEASEINTERFACE, &iface);
        }
        ::close(fd_);
    }

    void claim() {
        unsigned int iface = 0;
        if (::ioctl(fd_, USBDEVFS_CLAIMINTERFACE, &iface) < 0) throw_errno("Claim ISP interface");
        claimed_ = true;
    }

    void write(const std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms) override {
        if (transfer(kIspEpOut, const_cast<std::uint8_t*>(data), len, timeout_ms, "ISP write") != len) {
            throw std::runtime_error("Short ISP write");
        }
    }

    std::vector<std::uint8_t> read(std::size_t max_len, std::uint32_t timeout_ms) override {
        std::vector<std::uint8_t> buf(max_len, 0);
        buf.resize(transfer(kIspEpIn, buf.data(), buf.size(), timeout_ms, "ISP read"));
        return buf;
    }

private:
    std::size_t transfer(std::uint8_t ep, std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms, const char* op) {
        usbdevfs_bulktransfer bulk{};
        bulk.ep = ep;
        bulk.len = static_cast<unsigned int>(len);
        bulk.timeout = timeout_ms;
        bulk.data = data;
        const int n = ::ioctl(fd_, USBDEVFS_BULK, &bulk);
        if (n < 0) throw_errno(op);
        return static_cast<std::size_t>(n);
    }

    int fd_;
    bool claimed_ = false;
};

}  // namespace

IspState isp_state() {
    return find_nodes().empty() ? IspState::absent : IspState::ready;
}

std::unique_ptr<IspDevice> open_isp() {
    const auto nodes = find_nodes();
    if (nodes.size() != 1) {
        throw std::runtime_error("Expected 1 keyboard in ISP mode (040B:6821), found " + std::to_string(nodes.size()));
    }
    const int fd = ::open(nodes[0].c_str(), O_RDWR);
    if (fd < 0) throw_errno("Open ISP device (" + nodes[0] + ")");
    auto dev = std::make_unique<UsbfsIspDevice>(fd);
    dev->claim();
    return dev;
}

}  // namespace sk61
