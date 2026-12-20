#include "hid.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/IOReturn.h>
#include <IOKit/hid/IOHIDDevice.h>
#include <IOKit/hid/IOHIDKeys.h>
#include <IOKit/hid/IOHIDManager.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>

namespace sk61 {
namespace {

CFStringRef runloop_mode() {
    return CFSTR("org.open-sk61.hid.read");
}

std::string cfstring_to_utf8(CFTypeRef ref) {
    if (!ref || CFGetTypeID(ref) != CFStringGetTypeID()) return {};
    auto str = static_cast<CFStringRef>(ref);
    const CFIndex len = CFStringGetLength(str);
    const CFIndex max_sz = CFStringGetMaximumSizeForEncoding(len, kCFStringEncodingUTF8) + 1;
    std::string out(static_cast<std::size_t>(max_sz), '\0');
    if (!CFStringGetCString(str, out.data(), max_sz, kCFStringEncodingUTF8)) {
        return {};
    }
    out.resize(std::strlen(out.c_str()));
    return out;
}

std::uint32_t cfnumber_to_u32(CFTypeRef ref) {
    if (!ref || CFGetTypeID(ref) != CFNumberGetTypeID()) return 0;
    std::int64_t val = 0;
    if (!CFNumberGetValue(static_cast<CFNumberRef>(ref), kCFNumberSInt64Type, &val)) return 0;
    return static_cast<std::uint32_t>(val);
}

bool report_descriptor_has_report_ids(IOHIDDeviceRef dev) {
    CFTypeRef ref = IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDReportDescriptorKey));
    if (!ref || CFGetTypeID(ref) != CFDataGetTypeID()) return false;
    auto data = static_cast<CFDataRef>(ref);
    const auto* desc = CFDataGetBytePtr(data);
    const auto len = static_cast<std::size_t>(CFDataGetLength(data));

    std::size_t i = 0;
    while (i < len) {
        const std::uint8_t prefix = desc[i++];
        if (prefix == 0xFE) {
            if (i + 2 > len) break;
            i += 2 + desc[i];
            continue;
        }
        const std::size_t size_code = prefix & 0x03u;
        const std::size_t dsz = (size_code == 3u) ? 4u : size_code;
        if (i + dsz > len) break;
        const std::uint8_t type = (prefix >> 2) & 0x03u;
        const std::uint8_t tag  = (prefix >> 4) & 0x0Fu;
        if (type == 1u && tag == 0x8u) {  // Global: Report ID
            return true;
        }
        i += dsz;
    }
    return false;
}

std::string device_path_for_ref(IOHIDDeviceRef dev) {
    std::uint64_t entry_id = 0;
    io_service_t service = IOHIDDeviceGetService(dev);
    if (service != IO_OBJECT_NULL && IORegistryEntryGetRegistryEntryID(service, &entry_id) == KERN_SUCCESS) {
        char buf[48];
        std::snprintf(buf, sizeof(buf), "iokit://0x%016llx", static_cast<unsigned long long>(entry_id));
        return buf;
    }
    const std::uint32_t vid = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDVendorIDKey)));
    const std::uint32_t pid = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDProductIDKey)));
    const std::uint32_t loc = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDLocationIDKey)));
    const std::uint32_t up  = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDPrimaryUsagePageKey)));
    const std::uint32_t u   = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDPrimaryUsageKey)));
    char buf[96];
    std::snprintf(buf, sizeof(buf), "iokit://%04x:%04x:%08x:%04x:%04x", vid, pid, loc, up, u);
    return buf;
}

HidDeviceInfo inspect_device_ref(IOHIDDeviceRef dev, bool& has_report_ids) {
    HidDeviceInfo info{};
    info.path           = device_path_for_ref(dev);
    info.vid            = static_cast<std::uint16_t>(cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDVendorIDKey))));
    info.pid            = static_cast<std::uint16_t>(cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDProductIDKey))));
    info.device_version = static_cast<std::uint16_t>(cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDVersionNumberKey))));
    info.usage_page     = static_cast<std::uint16_t>(cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDPrimaryUsagePageKey))));
    info.usage          = static_cast<std::uint16_t>(cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDPrimaryUsageKey))));
    info.manufacturer   = cfstring_to_utf8(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDManufacturerKey)));
    info.product        = cfstring_to_utf8(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDProductKey)));
    info.serial         = cfstring_to_utf8(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDSerialNumberKey)));

    has_report_ids = report_descriptor_has_report_ids(dev);
    const std::uint32_t max_in   = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDMaxInputReportSizeKey)));
    const std::uint32_t max_out  = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDMaxOutputReportSizeKey)));
    const std::uint32_t max_feat = cfnumber_to_u32(IOHIDDeviceGetProperty(dev, CFSTR(kIOHIDMaxFeatureReportSizeKey)));

    // Normalize report sizes to Windows HidP_GetCaps convention (+1 byte for Report ID 0 when unnumbered)
    const std::uint32_t pad = has_report_ids ? 0u : 1u;
    info.input_length   = max_in   > 0 ? static_cast<std::uint16_t>(max_in + pad)   : 0u;
    info.output_length  = max_out  > 0 ? static_cast<std::uint16_t>(max_out + pad)  : 0u;
    info.feature_length = max_feat > 0 ? static_cast<std::uint16_t>(max_feat + pad) : 0u;
    return info;
}

std::string ioreturn_msg(const char* op, IOReturn kr) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s failed (IOReturn 0x%08X)", op, static_cast<unsigned>(kr));
    return buf;
}

class MacOsHidDevice final : public HidDevice {
public:
    MacOsHidDevice(IOHIDManagerRef mgr, IOHIDDeviceRef dev, HidDeviceInfo info, bool has_report_ids)
        : mgr_(mgr), dev_(dev), info_(std::move(info)), has_report_ids_(has_report_ids) {
        const std::size_t buf_sz = std::max<std::size_t>(info_.input_length, 65u);
        rx_buf_.resize(buf_sz, 0);
        IOHIDDeviceScheduleWithRunLoop(dev_, CFRunLoopGetCurrent(), runloop_mode());
        IOHIDDeviceRegisterInputReportCallback(
            dev_, rx_buf_.data(), static_cast<CFIndex>(rx_buf_.size()), &MacOsHidDevice::on_input_report, this);
    }

    ~MacOsHidDevice() override {
        if (dev_) {
            IOHIDDeviceRegisterInputReportCallback(dev_, rx_buf_.data(), static_cast<CFIndex>(rx_buf_.size()), nullptr, nullptr);
            IOHIDDeviceUnscheduleFromRunLoop(dev_, CFRunLoopGetCurrent(), runloop_mode());
            IOHIDDeviceClose(dev_, kIOHIDOptionsTypeNone);
            CFRelease(dev_);
        }
        if (mgr_) {
            IOHIDManagerClose(mgr_, kIOHIDOptionsTypeNone);
            CFRelease(mgr_);
        }
    }

    HidDeviceInfo inspect() const override { return info_; }

    std::size_t write(const std::uint8_t* data, std::size_t len, std::uint32_t) override {
        if (len == 0) return 0;
        const CFIndex report_id = static_cast<CFIndex>(data[0]);
        const std::uint8_t* payload = data;
        CFIndex payload_len = static_cast<CFIndex>(len);
        if (!has_report_ids_ && report_id == 0) {
            payload = data + 1;
            payload_len = static_cast<CFIndex>(len - 1);
        }
        const IOReturn kr = IOHIDDeviceSetReport(dev_, kIOHIDReportTypeOutput, report_id, payload, payload_len);
        if (kr != kIOReturnSuccess) {
            throw std::runtime_error(ioreturn_msg("IOHIDDeviceSetReport", kr));
        }
        return len;
    }

    std::vector<std::uint8_t> read(std::size_t len, std::uint32_t timeout_ms) override {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (queue_.empty()) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                throw std::runtime_error("HID read timed out");
            }
            const double rem_s = std::chrono::duration<double>(deadline - now).count();
            CFRunLoopRunInMode(runloop_mode(), rem_s, true);
        }
        auto pkt = std::move(queue_.front());
        queue_.pop_front();
        if (pkt.size() > len) pkt.resize(len);
        return pkt;
    }

private:
    static void on_input_report(
        void* ctx,
        IOReturn result,
        void*,
        IOHIDReportType type,
        std::uint32_t report_id,
        std::uint8_t* report,
        CFIndex report_len) {
        if (result != kIOReturnSuccess || type != kIOHIDReportTypeInput || report_len <= 0) return;
        auto* self = static_cast<MacOsHidDevice*>(ctx);
        std::vector<std::uint8_t> pkt;
        if (!self->has_report_ids_) {
            pkt.reserve(static_cast<std::size_t>(report_len) + 1u);
            pkt.push_back(static_cast<std::uint8_t>(report_id & 0xFFu));
            pkt.insert(pkt.end(), report, report + report_len);
        } else {
            pkt.assign(report, report + report_len);
        }
        self->queue_.push_back(std::move(pkt));
    }

    IOHIDManagerRef mgr_ = nullptr;
    IOHIDDeviceRef dev_ = nullptr;
    HidDeviceInfo info_;
    bool has_report_ids_ = false;
    std::vector<std::uint8_t> rx_buf_;
    std::deque<std::vector<std::uint8_t>> queue_;
};

}  // namespace

std::vector<HidDeviceInfo> enumerate_hid(std::uint16_t vid, std::uint16_t pid) {
    std::vector<HidDeviceInfo> results;
    IOHIDManagerRef mgr = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!mgr) return results;

    IOHIDManagerSetDeviceMatching(mgr, nullptr);
    if (IOHIDManagerOpen(mgr, kIOHIDOptionsTypeNone) != kIOReturnSuccess) {
        CFRelease(mgr);
        return results;
    }

    CFSetRef dev_set = IOHIDManagerCopyDevices(mgr);
    if (dev_set) {
        const CFIndex count = CFSetGetCount(dev_set);
        if (count > 0) {
            std::vector<const void*> raw_devs(static_cast<std::size_t>(count));
            CFSetGetValues(dev_set, raw_devs.data());
            for (const void* ptr : raw_devs) {
                auto dev = static_cast<IOHIDDeviceRef>(const_cast<void*>(ptr));
                bool has_rids = false;
                HidDeviceInfo info = inspect_device_ref(dev, has_rids);
                if (info.vid == vid && info.pid == pid) {
                    results.push_back(std::move(info));
                }
            }
        }
        CFRelease(dev_set);
    }

    IOHIDManagerClose(mgr, kIOHIDOptionsTypeNone);
    CFRelease(mgr);
    std::sort(results.begin(), results.end(),
              [](const HidDeviceInfo& a, const HidDeviceInfo& b) { return a.path < b.path; });
    return results;
}

std::unique_ptr<HidDevice> open_hid_rw(const std::string& path) {
    IOHIDManagerRef mgr = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!mgr) throw std::runtime_error("IOHIDManagerCreate failed");

    IOHIDManagerSetDeviceMatching(mgr, nullptr);
    const IOReturn open_mgr = IOHIDManagerOpen(mgr, kIOHIDOptionsTypeNone);
    if (open_mgr != kIOReturnSuccess) {
        CFRelease(mgr);
        throw std::runtime_error(ioreturn_msg("IOHIDManagerOpen", open_mgr));
    }

    IOHIDDeviceRef matched = nullptr;
    HidDeviceInfo matched_info{};
    bool matched_has_rids = false;

    CFSetRef dev_set = IOHIDManagerCopyDevices(mgr);
    if (dev_set) {
        const CFIndex count = CFSetGetCount(dev_set);
        if (count > 0) {
            std::vector<const void*> raw_devs(static_cast<std::size_t>(count));
            CFSetGetValues(dev_set, raw_devs.data());
            for (const void* ptr : raw_devs) {
                auto dev = static_cast<IOHIDDeviceRef>(const_cast<void*>(ptr));
                bool has_rids = false;
                HidDeviceInfo info = inspect_device_ref(dev, has_rids);
                if (info.path == path) {
                    matched = dev;
                    CFRetain(matched);
                    matched_info = std::move(info);
                    matched_has_rids = has_rids;
                    break;
                }
            }
        }
        CFRelease(dev_set);
    }

    if (!matched) {
        IOHIDManagerClose(mgr, kIOHIDOptionsTypeNone);
        CFRelease(mgr);
        throw std::runtime_error("HID device not found: " + path);
    }

    const IOReturn open_dev = IOHIDDeviceOpen(matched, kIOHIDOptionsTypeNone);
    if (open_dev != kIOReturnSuccess) {
        CFRelease(matched);
        IOHIDManagerClose(mgr, kIOHIDOptionsTypeNone);
        CFRelease(mgr);
        throw std::runtime_error(ioreturn_msg("IOHIDDeviceOpen", open_dev));
    }

    return std::make_unique<MacOsHidDevice>(mgr, matched, std::move(matched_info), matched_has_rids);
}

}  // namespace sk61
