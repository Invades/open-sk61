#include "hid.hpp"

#include <errno.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace sk61 {
namespace {

std::string errno_msg(const char* op, int err) {
    char buf[192];
    std::snprintf(buf, sizeof(buf), "%s (errno %d: %s)", op, err, std::strerror(err));
    return buf;
}

std::string read_sysfs_line(const fs::path& p) {
    std::ifstream in(p);
    if (!in) return {};
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ')) {
        line.pop_back();
    }
    return line;
}

std::vector<std::uint8_t> read_binary_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary | std::ios::ate);
    if (!in) return {};
    const auto sz = in.tellg();
    if (sz <= 0) return {};
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    in.read(reinterpret_cast<char*>(buf.data()), sz);
    return buf;
}

struct ParsedReportDesc {
    std::uint16_t usage_page = 0;
    std::uint16_t usage = 0;
    std::uint16_t input_length = 0;
    std::uint16_t output_length = 0;
    std::uint16_t feature_length = 0;
    bool has_report_ids = false;
};

ParsedReportDesc parse_hid_report_descriptor(const std::uint8_t* desc, std::size_t len) {
    ParsedReportDesc out{};
    std::uint32_t cur_usage_page = 0;
    std::uint32_t cur_usage = 0;
    bool have_top_usage = false;
    std::uint32_t report_size = 0;
    std::uint32_t report_count = 0;
    std::uint8_t cur_report_id = 0;
    std::unordered_map<std::uint8_t, std::size_t> in_bits, out_bits, feat_bits;

    std::size_t i = 0;
    while (i < len) {
        const std::uint8_t prefix = desc[i++];
        if (prefix == 0xFE) {
            // Long item: next byte is data size, then tag, then data
            if (i + 2 > len) break;
            const std::size_t dsz = desc[i];
            i += 2 + dsz;
            continue;
        }
        const std::size_t size_code = prefix & 0x03u;
        const std::size_t dsz = (size_code == 3u) ? 4u : size_code;
        if (i + dsz > len) break;

        std::uint32_t val = 0;
        for (std::size_t b = 0; b < dsz; ++b) {
            val |= static_cast<std::uint32_t>(desc[i + b]) << (8u * b);
        }
        i += dsz;

        const std::uint8_t type = (prefix >> 2) & 0x03u;
        const std::uint8_t tag  = (prefix >> 4) & 0x0Fu;

        if (type == 1u) {  // Global item
            switch (tag) {
                case 0x0u: cur_usage_page = val; break;
                case 0x7u: report_size = val; break;
                case 0x8u: cur_report_id = static_cast<std::uint8_t>(val & 0xFFu); out.has_report_ids = true; break;
                case 0x9u: report_count = val; break;
                default: break;
            }
        } else if (type == 2u) {  // Local item
            if (tag == 0x0u && !have_top_usage) {
                cur_usage = val;
            }
        } else if (type == 0u) {  // Main item
            if (tag == 0xAu && !have_top_usage) {  // Collection
                out.usage_page = static_cast<std::uint16_t>(cur_usage_page & 0xFFFFu);
                out.usage      = static_cast<std::uint16_t>(cur_usage & 0xFFFFu);
                have_top_usage = true;
            } else if (tag == 0x8u) {  // Input
                in_bits[cur_report_id] += static_cast<std::size_t>(report_size) * report_count;
            } else if (tag == 0x9u) {  // Output
                out_bits[cur_report_id] += static_cast<std::size_t>(report_size) * report_count;
            } else if (tag == 0xBu) {  // Feature
                feat_bits[cur_report_id] += static_cast<std::size_t>(report_size) * report_count;
            }
            cur_usage = 0;
        }
    }

    auto max_bytes = [](const std::unordered_map<std::uint8_t, std::size_t>& m) -> std::uint16_t {
        std::size_t best = 0;
        for (const auto& kv : m) {
            const std::size_t bytes = (kv.second + 7u) / 8u;
            if (bytes > best) best = bytes;
        }
        // Match Windows HidP_GetCaps convention: +1 byte for Report ID
        return best > 0 ? static_cast<std::uint16_t>(best + 1u) : 0u;
    };

    out.input_length   = max_bytes(in_bits);
    out.output_length  = max_bytes(out_bits);
    out.feature_length = max_bytes(feat_bits);
    return out;
}

fs::path find_usb_device_dir(const fs::path& hid_dev_dir) {
    std::error_code ec;
    fs::path cur = fs::canonical(hid_dev_dir, ec);
    if (ec) return {};
    for (int depth = 0; depth < 6 && !cur.empty(); ++depth) {
        if (fs::exists(cur / "idVendor", ec) && fs::exists(cur / "idProduct", ec)) {
            return cur;
        }
        if (cur == cur.parent_path()) break;
        cur = cur.parent_path();
    }
    return {};
}

bool parse_hid_id_line(const std::string& line, std::uint16_t& vid_out, std::uint16_t& pid_out) {
    // Format: HID_ID=0003:00001209:00006159
    unsigned int bus = 0, vid = 0, pid = 0;
    if (std::sscanf(line.c_str(), "HID_ID=%x:%x:%x", &bus, &vid, &pid) == 3) {
        vid_out = static_cast<std::uint16_t>(vid & 0xFFFFu);
        pid_out = static_cast<std::uint16_t>(pid & 0xFFFFu);
        return true;
    }
    return false;
}

HidDeviceInfo inspect_sysfs_hidraw(const std::string& hidraw_name, const std::string& dev_path, bool& has_report_ids) {
    HidDeviceInfo info{};
    info.path = dev_path;
    has_report_ids = false;

    const fs::path sys_dev = fs::path("/sys/class/hidraw") / hidraw_name / "device";
    std::ifstream uev(sys_dev / "uevent");
    std::string line;
    while (std::getline(uev, line)) {
        if (line.rfind("HID_ID=", 0) == 0) {
            parse_hid_id_line(line, info.vid, info.pid);
        } else if (line.rfind("HID_NAME=", 0) == 0) {
            info.product = line.substr(9);
        } else if (line.rfind("HID_UNIQ=", 0) == 0) {
            info.serial = line.substr(9);
        }
    }

    const fs::path usb_dir = find_usb_device_dir(sys_dev);
    if (!usb_dir.empty()) {
        const std::string mfr = read_sysfs_line(usb_dir / "manufacturer");
        if (!mfr.empty()) info.manufacturer = mfr;
        const std::string prod = read_sysfs_line(usb_dir / "product");
        if (!prod.empty()) info.product = prod;
        const std::string ser = read_sysfs_line(usb_dir / "serial");
        if (!ser.empty()) info.serial = ser;
        const std::string bcd = read_sysfs_line(usb_dir / "bcdDevice");
        if (!bcd.empty()) {
            try {
                info.device_version = static_cast<std::uint16_t>(std::stoul(bcd, nullptr, 16));
            } catch (...) {
            }
        }
    }

    const auto rdesc = read_binary_file(sys_dev / "report_descriptor");
    if (!rdesc.empty()) {
        const auto parsed = parse_hid_report_descriptor(rdesc.data(), rdesc.size());
        info.usage_page     = parsed.usage_page;
        info.usage          = parsed.usage;
        info.input_length   = parsed.input_length;
        info.output_length  = parsed.output_length;
        info.feature_length = parsed.feature_length;
        has_report_ids      = parsed.has_report_ids;
    }
    return info;
}

class LinuxHidDevice final : public HidDevice {
public:
    LinuxHidDevice(int fd, std::string path, HidDeviceInfo info, bool has_report_ids)
        : fd_(fd), path_(std::move(path)), info_(std::move(info)), has_report_ids_(has_report_ids) {}

    ~LinuxHidDevice() override {
        if (fd_ >= 0) ::close(fd_);
    }

    HidDeviceInfo inspect() const override { return info_; }

    std::size_t write(const std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms) override {
        struct pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLOUT;
        const int pr = ::poll(&pfd, 1, static_cast<int>(timeout_ms));
        if (pr == 0) throw std::runtime_error("HID write timed out");
        if (pr < 0) throw std::runtime_error(errno_msg("poll(POLLOUT)", errno));

        const ssize_t n = ::write(fd_, data, len);
        if (n < 0) throw std::runtime_error(errno_msg("write(hidraw)", errno));
        return static_cast<std::size_t>(n);
    }

    std::vector<std::uint8_t> read(std::size_t len, std::uint32_t timeout_ms) override {
        struct pollfd pfd{};
        pfd.fd = fd_;
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1, static_cast<int>(timeout_ms));
        if (pr == 0) throw std::runtime_error("HID read timed out");
        if (pr < 0) throw std::runtime_error(errno_msg("poll(POLLIN)", errno));

        if (!has_report_ids_) {
            // Linux hidraw omits the leading 0x00 report ID when a descriptor has no Report ID items.
            // Prepend 0x00 so callers see the exact same [report_id, payload...] layout on Windows & Linux.
            std::vector<std::uint8_t> out(len, 0);
            const std::size_t expect = len > 0 ? (len - 1u) : 0u;
            const ssize_t n = ::read(fd_, expect > 0 ? &out[1] : out.data(), expect);
            if (n < 0) throw std::runtime_error(errno_msg("read(hidraw)", errno));
            out[0] = 0x00;
            out.resize(static_cast<std::size_t>(n) + 1u);
            return out;
        }

        std::vector<std::uint8_t> out(len, 0);
        const ssize_t n = ::read(fd_, out.data(), out.size());
        if (n < 0) throw std::runtime_error(errno_msg("read(hidraw)", errno));
        out.resize(static_cast<std::size_t>(n));
        return out;
    }

private:
    int fd_ = -1;
    std::string path_;
    HidDeviceInfo info_;
    bool has_report_ids_ = false;
};

}  // namespace

std::vector<HidDeviceInfo> enumerate_hid(std::uint16_t vid, std::uint16_t pid) {
    std::vector<HidDeviceInfo> results;
    std::error_code ec;
    const fs::path base("/sys/class/hidraw");
    if (!fs::exists(base, ec)) return results;

    std::vector<std::string> names;
    for (const auto& entry : fs::directory_iterator(base, ec)) {
        names.push_back(entry.path().filename().string());
    }
    std::sort(names.begin(), names.end());

    for (const auto& name : names) {
        bool has_rids = false;
        const std::string dev_path = "/dev/" + name;
        HidDeviceInfo info = inspect_sysfs_hidraw(name, dev_path, has_rids);
        if (info.vid == vid && info.pid == pid) {
            results.push_back(std::move(info));
        }
    }
    return results;
}

std::unique_ptr<HidDevice> open_hid_rw(const std::string& path) {
    const int fd = ::open(path.c_str(), O_RDWR | O_NONBLOCK);
    if (fd < 0) {
        throw std::runtime_error(errno_msg(("Open HID device (" + path + ")").c_str(), errno));
    }

    // Derive hidraw name (e.g. "/dev/hidraw3" -> "hidraw3") for sysfs metadata
    const std::string name = fs::path(path).filename().string();
    bool has_rids = false;
    HidDeviceInfo info = inspect_sysfs_hidraw(name, path, has_rids);

    // Fallback to ioctl if sysfs report_descriptor was unavailable
    if (info.vid == 0 && info.pid == 0) {
        hidraw_devinfo raw_info{};
        if (::ioctl(fd, HIDIOCGRAWINFO, &raw_info) == 0) {
            info.vid = static_cast<std::uint16_t>(raw_info.vendor);
            info.pid = static_cast<std::uint16_t>(raw_info.product);
        }
    }
    if (info.input_length == 0 && info.output_length == 0) {
        int desc_size = 0;
        if (::ioctl(fd, HIDIOCGRDESCSIZE, &desc_size) == 0 && desc_size > 0 && desc_size <= HID_MAX_DESCRIPTOR_SIZE) {
            hidraw_report_descriptor rdesc{};
            rdesc.size = static_cast<std::uint32_t>(desc_size);
            if (::ioctl(fd, HIDIOCGRDESC, &rdesc) == 0) {
                const auto parsed = parse_hid_report_descriptor(rdesc.value, rdesc.size);
                info.usage_page     = parsed.usage_page;
                info.usage          = parsed.usage;
                info.input_length   = parsed.input_length;
                info.output_length  = parsed.output_length;
                info.feature_length = parsed.feature_length;
                has_rids            = parsed.has_report_ids;
            }
        }
    }

    return std::make_unique<LinuxHidDevice>(fd, path, std::move(info), has_rids);
}

}  // namespace sk61
