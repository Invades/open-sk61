#include "isp.hpp"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOCFPlugIn.h>
#include <IOKit/IOKitLib.h>
#include <IOKit/usb/IOUSBLib.h>

#include <cstdio>
#include <stdexcept>
#include <string>

namespace sk61 {
namespace {

void check(IOReturn kr, const char* op) {
    if (kr == kIOReturnSuccess) return;
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s failed (IOReturn 0x%08X)", op, static_cast<unsigned>(kr));
    throw std::runtime_error(buf);
}

void set_number(CFMutableDictionaryRef dict, CFStringRef key, std::int32_t value) {
    CFNumberRef num = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &value);
    CFDictionarySetValue(dict, key, num);
    CFRelease(num);
}

// Caller releases. IO_OBJECT_NULL if no keyboard is in ISP mode.
io_service_t find_service() {
    CFMutableDictionaryRef match = IOServiceMatching(kIOUSBDeviceClassName);
    if (!match) return IO_OBJECT_NULL;
    set_number(match, CFSTR(kUSBVendorID), kIspVid);
    set_number(match, CFSTR(kUSBProductID), kIspPid);
    return IOServiceGetMatchingService(MACH_PORT_NULL, match);  // Consumes match
}

// Consumes service.
template <typename Interface>
Interface** query_interface(io_service_t service, CFUUIDRef client_type, CFUUIDRef interface_id, const char* op) {
    IOCFPlugInInterface** plugin = nullptr;
    SInt32 score = 0;
    const IOReturn kr = IOCreatePlugInInterfaceForService(service, client_type, kIOCFPlugInInterfaceID, &plugin, &score);
    IOObjectRelease(service);
    check(kr, op);

    Interface** out = nullptr;
    const HRESULT hr = (*plugin)->QueryInterface(plugin, CFUUIDGetUUIDBytes(interface_id), reinterpret_cast<LPVOID*>(&out));
    (*plugin)->Release(plugin);
    if (hr != S_OK || !out) throw std::runtime_error(std::string(op) + " failed (QueryInterface)");
    return out;
}

class MacOsIspDevice final : public IspDevice {
public:
    ~MacOsIspDevice() override {
        if (intf_) {
            if (intf_open_) (*intf_)->USBInterfaceClose(intf_);
            (*intf_)->Release(intf_);
        }
        if (dev_) {
            if (dev_open_) (*dev_)->USBDeviceClose(dev_);
            (*dev_)->Release(dev_);
        }
    }

    void open(io_service_t service) {
        dev_ = query_interface<IOUSBDeviceInterface182>(
            service, kIOUSBDeviceUserClientTypeID, kIOUSBDeviceInterfaceID182, "Open ISP device");
        check((*dev_)->USBDeviceOpen(dev_), "USBDeviceOpen");
        dev_open_ = true;

        IOUSBConfigurationDescriptorPtr config = nullptr;
        check((*dev_)->GetConfigurationDescriptorPtr(dev_, 0, &config), "GetConfigurationDescriptorPtr");
        check((*dev_)->SetConfiguration(dev_, config->bConfigurationValue), "SetConfiguration");

        IOUSBFindInterfaceRequest request{};
        request.bInterfaceClass    = kIOUSBFindInterfaceDontCare;
        request.bInterfaceSubClass = kIOUSBFindInterfaceDontCare;
        request.bInterfaceProtocol = kIOUSBFindInterfaceDontCare;
        request.bAlternateSetting  = kIOUSBFindInterfaceDontCare;
        io_iterator_t it = IO_OBJECT_NULL;
        check((*dev_)->CreateInterfaceIterator(dev_, &request, &it), "CreateInterfaceIterator");
        const io_service_t intf_service = IOIteratorNext(it);
        IOObjectRelease(it);
        if (intf_service == IO_OBJECT_NULL) throw std::runtime_error("ISP interface not found");

        intf_ = query_interface<IOUSBInterfaceInterface182>(
            intf_service, kIOUSBInterfaceUserClientTypeID, kIOUSBInterfaceInterfaceID182, "Open ISP interface");
        check((*intf_)->USBInterfaceOpen(intf_), "USBInterfaceOpen");
        intf_open_ = true;

        UInt8 count = 0;
        check((*intf_)->GetNumEndpoints(intf_, &count), "GetNumEndpoints");
        for (UInt8 pipe = 1; pipe <= count; ++pipe) {
            UInt8 direction = 0, number = 0, type = 0, interval = 0;
            UInt16 max_packet = 0;
            check((*intf_)->GetPipeProperties(intf_, pipe, &direction, &number, &type, &max_packet, &interval),
                  "GetPipeProperties");
            if (type != kUSBBulk) continue;
            if (direction == kUSBOut && number == kIspEpOut) out_pipe_ = pipe;
            if (direction == kUSBIn && number == (kIspEpIn & 0x7Fu)) in_pipe_ = pipe;
        }
        if (out_pipe_ == 0 || in_pipe_ == 0) throw std::runtime_error("Unexpected ISP endpoints");
    }

    void write(const std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms) override {
        check((*intf_)->WritePipeTO(intf_, out_pipe_, const_cast<std::uint8_t*>(data), static_cast<UInt32>(len),
                                    timeout_ms, timeout_ms),
              "ISP write");
    }

    std::vector<std::uint8_t> read(std::size_t max_len, std::uint32_t timeout_ms) override {
        std::vector<std::uint8_t> buf(max_len, 0);
        UInt32 size = static_cast<UInt32>(buf.size());
        check((*intf_)->ReadPipeTO(intf_, in_pipe_, buf.data(), &size, timeout_ms, timeout_ms), "ISP read");
        buf.resize(size);
        return buf;
    }

private:
    IOUSBDeviceInterface182** dev_ = nullptr;
    IOUSBInterfaceInterface182** intf_ = nullptr;
    bool dev_open_ = false;
    bool intf_open_ = false;
    UInt8 out_pipe_ = 0;
    UInt8 in_pipe_ = 0;
};

}  // namespace

IspState isp_state() {
    const io_service_t service = find_service();
    if (service == IO_OBJECT_NULL) return IspState::absent;
    IOObjectRelease(service);
    return IspState::ready;
}

std::unique_ptr<IspDevice> open_isp() {
    const io_service_t service = find_service();
    if (service == IO_OBJECT_NULL) throw std::runtime_error("No keyboard in ISP mode (040B:6821)");
    auto dev = std::make_unique<MacOsIspDevice>();
    dev->open(service);
    return dev;
}

}  // namespace sk61
