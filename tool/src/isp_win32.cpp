#include "isp.hpp"

#include <windows.h>
#include <setupapi.h>
#include <winusb.h>

#include <stdexcept>
#include <string>
#include <system_error>

namespace sk61 {
namespace {

// GUID_DEVINTERFACE_USB_DEVICE: registered by the hub driver for every USB device, so it
// works even when WinUSB was bound without a custom interface GUID (Device Manager).
constexpr GUID kUsbDeviceGuid =
    {0xA5DCBF10, 0x6530, 0x11D2, {0x90, 0x1F, 0x00, 0xC0, 0x4F, 0xB9, 0x51, 0xED}};

[[noreturn]] void throw_win32(const char* op) {
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), op);
}

struct IspNode {
    std::wstring instance;
    std::wstring service;
};

std::vector<IspNode> find_nodes() {
    static constexpr wchar_t kPrefix[] = L"USB\\VID_040B&PID_6821\\";
    std::vector<IspNode> nodes;
    HDEVINFO set = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_PRESENT | DIGCF_ALLCLASSES);
    if (set == INVALID_HANDLE_VALUE) throw_win32("Enumerate USB devices");

    SP_DEVINFO_DATA info{};
    info.cbSize = sizeof(info);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); ++i) {
        wchar_t instance[256]{};
        if (!SetupDiGetDeviceInstanceIdW(set, &info, instance, 256, nullptr)) continue;
        if (_wcsnicmp(instance, kPrefix, std::size(kPrefix) - 1) != 0) continue;
        wchar_t service[128]{};
        SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_SERVICE, nullptr,
                                          reinterpret_cast<BYTE*>(service), sizeof(service) - sizeof(wchar_t), nullptr);
        nodes.push_back({instance, service});
    }
    SetupDiDestroyDeviceInfoList(set);
    return nodes;
}

std::wstring interface_path(const std::wstring& instance) {
    HDEVINFO set = SetupDiGetClassDevsW(&kUsbDeviceGuid, instance.c_str(), nullptr,
                                        DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) return {};

    std::wstring path;
    SP_DEVICE_INTERFACE_DATA iface{};
    iface.cbSize = sizeof(iface);
    if (SetupDiEnumDeviceInterfaces(set, nullptr, &kUsbDeviceGuid, 0, &iface)) {
        DWORD needed = 0;
        SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &needed, nullptr);
        if (needed > 0) {
            std::vector<std::uint8_t> buf(needed, 0);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (SetupDiGetDeviceInterfaceDetailW(set, &iface, detail, needed, nullptr, nullptr)) {
                path = detail->DevicePath;
            }
        }
    }
    SetupDiDestroyDeviceInfoList(set);
    return path;
}

class WinUsbIspDevice final : public IspDevice {
public:
    explicit WinUsbIspDevice(HANDLE file) : file_(file) {}
    ~WinUsbIspDevice() override {
        if (usb_) WinUsb_Free(usb_);
        CloseHandle(file_);
    }

    void initialize() {
        if (!WinUsb_Initialize(file_, &usb_)) throw_win32("Initialize WinUSB");
        bool has_out = false;
        bool has_in = false;
        WINUSB_PIPE_INFORMATION pipe{};
        for (UCHAR i = 0; WinUsb_QueryPipe(usb_, 0, i, &pipe); ++i) {
            if (pipe.PipeType != UsbdPipeTypeBulk) continue;
            has_out |= pipe.PipeId == kIspEpOut;
            has_in  |= pipe.PipeId == kIspEpIn;
        }
        if (!has_out || !has_in) throw std::runtime_error("Unexpected ISP endpoints");
    }

    void write(const std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms) override {
        set_timeout(kIspEpOut, timeout_ms);
        ULONG sent = 0;
        if (!WinUsb_WritePipe(usb_, kIspEpOut, const_cast<PUCHAR>(data), static_cast<ULONG>(len), &sent, nullptr)) {
            throw_win32("ISP write");
        }
        if (sent != len) throw std::runtime_error("Short ISP write");
    }

    std::vector<std::uint8_t> read(std::size_t max_len, std::uint32_t timeout_ms) override {
        set_timeout(kIspEpIn, timeout_ms);
        std::vector<std::uint8_t> buf(max_len, 0);
        ULONG got = 0;
        if (!WinUsb_ReadPipe(usb_, kIspEpIn, buf.data(), static_cast<ULONG>(buf.size()), &got, nullptr)) {
            throw_win32("ISP read");
        }
        buf.resize(got);
        return buf;
    }

private:
    void set_timeout(UCHAR pipe, ULONG timeout_ms) {
        if (!WinUsb_SetPipePolicy(usb_, pipe, PIPE_TRANSFER_TIMEOUT, sizeof(timeout_ms), &timeout_ms)) {
            throw_win32("Set ISP timeout");
        }
    }

    HANDLE file_;
    WINUSB_INTERFACE_HANDLE usb_ = nullptr;
};

}  // namespace

IspState isp_state() {
    const auto nodes = find_nodes();
    if (nodes.empty()) return IspState::absent;
    for (const auto& n : nodes) {
        if (_wcsicmp(n.service.c_str(), L"WINUSB") == 0 && !interface_path(n.instance).empty()) {
            return IspState::ready;
        }
    }
    return IspState::no_driver;
}

std::unique_ptr<IspDevice> open_isp() {
    const auto nodes = find_nodes();
    if (nodes.size() != 1) {
        throw std::runtime_error("Expected 1 keyboard in ISP mode (040B:6821), found " + std::to_string(nodes.size()));
    }
    const std::wstring path = interface_path(nodes[0].instance);
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (file == INVALID_HANDLE_VALUE) throw_win32("Open ISP device");
    auto dev = std::make_unique<WinUsbIspDevice>(file);
    dev->initialize();
    return dev;
}

}  // namespace sk61
