#include "hid.hpp"

#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <stdexcept>

namespace sk61 {
namespace {

std::string wide_to_utf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<std::size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring utf8_to_wide(const std::string& str) {
    if (str.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, nullptr, 0);
    if (needed <= 1) return {};
    std::wstring out(static_cast<std::size_t>(needed - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.c_str(), -1, out.data(), needed);
    return out;
}

std::string win32_error_msg(const char* op, DWORD err) {
    wchar_t* msg_buf = nullptr;
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD len = FormatMessageW(flags, nullptr, err, 0, reinterpret_cast<LPWSTR>(&msg_buf), 0, nullptr);
    std::string detail;
    if (len > 0 && msg_buf) {
        detail = wide_to_utf8(msg_buf);
        while (!detail.empty() && (detail.back() == '\r' || detail.back() == '\n' || detail.back() == ' ')) {
            detail.pop_back();
        }
        LocalFree(msg_buf);
    }
    char prefix[128];
    std::snprintf(prefix, sizeof(prefix), "%s (Win32 error %lu)", op, static_cast<unsigned long>(err));
    return detail.empty() ? std::string(prefix) : (std::string(prefix) + ": " + detail);
}

HidDeviceInfo inspect_handle(HANDLE h, const std::string& path) {
    HidDeviceInfo info{};
    info.path = path;

    HIDD_ATTRIBUTES attrs{};
    attrs.Size = sizeof(attrs);
    if (!HidD_GetAttributes(h, &attrs)) {
        throw std::runtime_error(win32_error_msg("HidD_GetAttributes", GetLastError()));
    }
    info.vid = attrs.VendorID;
    info.pid = attrs.ProductID;
    info.device_version = attrs.VersionNumber;

    PHIDP_PREPARSED_DATA preparsed = nullptr;
    if (!HidD_GetPreparsedData(h, &preparsed)) {
        throw std::runtime_error(win32_error_msg("HidD_GetPreparsedData", GetLastError()));
    }
    HIDP_CAPS caps{};
    NTSTATUS status = HidP_GetCaps(preparsed, &caps);
    HidD_FreePreparsedData(preparsed);
    if (status != HIDP_STATUS_SUCCESS) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "HidP_GetCaps failed: 0x%08lX", static_cast<unsigned long>(status));
        throw std::runtime_error(buf);
    }

    info.usage          = caps.Usage;
    info.usage_page     = caps.UsagePage;
    info.input_length   = caps.InputReportByteLength;
    info.output_length  = caps.OutputReportByteLength;
    info.feature_length = caps.FeatureReportByteLength;

    wchar_t wbuf[128];
    if (HidD_GetManufacturerString(h, wbuf, sizeof(wbuf))) info.manufacturer = wide_to_utf8(wbuf);
    if (HidD_GetProductString(h, wbuf, sizeof(wbuf)))      info.product      = wide_to_utf8(wbuf);
    if (HidD_GetSerialNumberString(h, wbuf, sizeof(wbuf))) info.serial       = wide_to_utf8(wbuf);
    return info;
}

class Win32HidDevice final : public HidDevice {
public:
    Win32HidDevice(HANDLE h, std::string path) : handle_(h), path_(std::move(path)) {}
    ~Win32HidDevice() override {
        if (handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
    }

    HidDeviceInfo inspect() const override {
        return inspect_handle(handle_, path_);
    }

    std::size_t write(const std::uint8_t* data, std::size_t len, std::uint32_t timeout_ms) override {
        return transfer(const_cast<std::uint8_t*>(data), len, timeout_ms, true);
    }

    std::vector<std::uint8_t> read(std::size_t len, std::uint32_t timeout_ms) override {
        std::vector<std::uint8_t> buf(len, 0);
        const std::size_t n = transfer(buf.data(), buf.size(), timeout_ms, false);
        buf.resize(n);
        return buf;
    }

private:
    std::size_t transfer(std::uint8_t* buf, std::size_t len, std::uint32_t timeout_ms, bool is_write) {
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ev) throw std::runtime_error(win32_error_msg("CreateEventW", GetLastError()));

        OVERLAPPED ov{};
        ov.hEvent = ev;
        DWORD count = 0;
        bool pending = false;

        auto cleanup = [&]() {
            if (pending) {
                CancelIoEx(handle_, &ov);
                DWORD dummy = 0;
                GetOverlappedResult(handle_, &ov, &dummy, TRUE);
            }
            CloseHandle(ev);
        };

        try {
            BOOL ok = is_write
                ? WriteFile(handle_, buf, static_cast<DWORD>(len), &count, &ov)
                : ReadFile(handle_, buf, static_cast<DWORD>(len), &count, &ov);
            if (!ok) {
                DWORD err = GetLastError();
                if (err != ERROR_IO_PENDING) {
                    throw std::runtime_error(win32_error_msg(is_write ? "WriteFile" : "ReadFile", err));
                }
                pending = true;
                DWORD w = WaitForSingleObject(ev, timeout_ms);
                if (w == WAIT_TIMEOUT) {
                    throw std::runtime_error("HID transfer timed out");
                }
                if (w != WAIT_OBJECT_0) {
                    throw std::runtime_error(win32_error_msg("WaitForSingleObject", GetLastError()));
                }
            }
            if (!GetOverlappedResult(handle_, &ov, &count, FALSE)) {
                throw std::runtime_error(win32_error_msg("GetOverlappedResult", GetLastError()));
            }
            pending = false;
            cleanup();
            return static_cast<std::size_t>(count);
        } catch (...) {
            cleanup();
            throw;
        }
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
    std::string path_;
};

}  // namespace

std::vector<HidDeviceInfo> enumerate_hid(std::uint16_t vid, std::uint16_t pid) {
    char token[32];
    std::snprintf(token, sizeof(token), "vid_%04x&pid_%04x", vid, pid);

    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);
    HDEVINFO hdev = SetupDiGetClassDevsW(&hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (hdev == INVALID_HANDLE_VALUE) {
        return {};
    }

    std::vector<HidDeviceInfo> results;
    for (DWORD idx = 0;; ++idx) {
        SP_DEVICE_INTERFACE_DATA did{};
        did.cbSize = sizeof(did);
        if (!SetupDiEnumDeviceInterfaces(hdev, nullptr, &hid_guid, idx, &did)) {
            break;
        }

        DWORD req = 0;
        SetupDiGetDeviceInterfaceDetailW(hdev, &did, nullptr, 0, &req, nullptr);
        if (req == 0) continue;

        std::vector<std::uint8_t> detail_buf(req, 0);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(detail_buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);

        SP_DEVINFO_DATA dev_info{};
        dev_info.cbSize = sizeof(dev_info);
        if (!SetupDiGetDeviceInterfaceDetailW(hdev, &did, detail, req, nullptr, &dev_info)) {
            continue;
        }

        std::string path = wide_to_utf8(detail->DevicePath);
        std::string lower = path;
        std::transform(lower.begin(), lower.end(), lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower.find(token) == std::string::npos) {
            continue;
        }

        HANDLE h = CreateFileW(detail->DevicePath, 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            HidDeviceInfo err_info{};
            err_info.path = path;
            err_info.inspection_error = win32_error_msg("CreateFileW", GetLastError());
            results.push_back(std::move(err_info));
            continue;
        }
        try {
            results.push_back(inspect_handle(h, path));
        } catch (const std::exception& exc) {
            HidDeviceInfo err_info{};
            err_info.path = path;
            err_info.inspection_error = exc.what();
            results.push_back(std::move(err_info));
        }
        CloseHandle(h);
    }

    SetupDiDestroyDeviceInfoList(hdev);
    return results;
}

std::unique_ptr<HidDevice> open_hid_rw(const std::string& path) {
    std::wstring wpath = utf8_to_wide(path);
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                           OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        throw std::runtime_error(win32_error_msg("Open HID device", GetLastError()));
    }
    return std::make_unique<Win32HidDevice>(h, path);
}

}  // namespace sk61
