#include "cdboot.hpp"
#include "hid.hpp"
#include "isp.hpp"
#include "stock.hpp"
#include "via.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace sk61;

std::string json_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '\\': out += "\\\\"; break;
            case '"':  out += "\\\""; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::vector<std::uint8_t> read_file_bytes(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("Failed to open file: " + path);
    const std::streamsize sz = in.tellg();
    if (sz < 0) throw std::runtime_error("Failed to determine file size: " + path);
    in.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    if (sz > 0 && !in.read(reinterpret_cast<char*>(buf.data()), sz)) {
        throw std::runtime_error("Failed to read file: " + path);
    }
    return buf;
}

// The one interface per keyboard that accepts commands (the others are keyboard/media).
bool is_command_interface(const HidDeviceInfo& d) {
    if (!d.inspection_error.empty()) return false;
    if (d.vid == kOpenViaVid) return d.usage_page == kViaUsagePage && d.usage == kViaUsage;
    return d.usage_page >= 0xFF00 && d.input_length == 65 && d.output_length == 65;
}

std::optional<HidDeviceInfo> find_command_interface(std::uint16_t vid, std::uint16_t pid) {
    for (const auto& d : enumerate_hid(vid, pid)) {
        if (is_command_interface(d)) return d;
    }
    return std::nullopt;
}

std::array<std::uint8_t, 64> cdboot_xfer(HidDevice& dev, const std::array<std::uint8_t, 64>& pkt, std::uint32_t timeout_ms) {
    std::array<std::uint8_t, 65> tx{};
    tx[0] = 0x00;
    std::memcpy(&tx[1], pkt.data(), 64);
    if (dev.write(tx.data(), tx.size(), timeout_ms) != 65) {
        throw ProtocolError("Short 65-byte HID output report");
    }
    const auto rx = dev.read(65, timeout_ms);
    if (rx.size() != 65 || rx[0] != 0) {
        throw ProtocolError("Malformed 65-byte HID input report");
    }
    std::array<std::uint8_t, 64> out{};
    std::memcpy(out.data(), &rx[1], 64);
    return out;
}

// Mode switch (cmd 0x03): 1 = application, 2 = CDBoot, 3 = mask-ROM ISP. No reply.
void send_mode_switch(HidDevice& dev, std::uint8_t mode, std::uint32_t timeout_ms) {
    std::array<std::uint8_t, 65> tx{};
    const auto pkt = make_packet(3, mode);
    std::memcpy(&tx[1], pkt.data(), 64);
    dev.write(tx.data(), tx.size(), timeout_ms);
}

// Works in both CDBoot and the stock firmware. Empty if there is no valid record;
// transport errors still throw.
std::optional<ModelRecord> read_model_record(HidDevice& dev, std::uint32_t timeout_ms) {
    try {
        const auto reply = parse_cdboot_reply(cdboot_xfer(dev, make_packet(1, 8), timeout_ms), 1, 8);
        ModelRecord rec{};
        std::memcpy(rec.data(), reply.data(), rec.size());
        if (model_record_valid(rec)) return rec;
    } catch (const RejectedError&) {
        // Treated the same as a blank record
    }
    return std::nullopt;
}

// Continues a JSON object. A keyboard that cannot be queried never fails the command.
void print_model_fields(const HidDeviceInfo& d, const std::string& indent, std::uint32_t timeout_ms) {
    const std::string sep = ",\n" + indent;
    std::string error = d.vid == kOpenViaVid
        ? "Not reported (firmware older than v1.1.0, or no valid record)"
        : "No valid model record";
    try {
        auto dev = open_hid_rw(d.path);
        const auto rec = d.vid == kOpenViaVid ? via_read_model_record(*dev, timeout_ms)
                                              : read_model_record(*dev, timeout_ms);
        if (rec) {
            const std::uint32_t id = read_le32(rec->data());
            std::cout << sep << "\"model_id\": " << id
                      << sep << "\"model_supported\": " << (model_supported(id) ? "true" : "false");
            return;
        }
    } catch (const std::exception& exc) {
        error = exc.what();
    }
    std::cout << sep << "\"model_id\": null"
              << sep << "\"model_id_error\": \"" << json_escape(error) << "\"";
}

void print_hid_list(const char* name, const std::vector<HidDeviceInfo>& devs, bool trailing_comma) {
    std::cout << "  \"" << name << "\": [";
    for (std::size_t i = 0; i < devs.size(); ++i) {
        const auto& d = devs[i];
        std::cout << (i == 0 ? "\n" : ",\n") << "    {\n";
        std::cout << "      \"path\": \"" << json_escape(d.path) << "\"";
        if (!d.inspection_error.empty()) {
            std::cout << ",\n      \"inspection_error\": \"" << json_escape(d.inspection_error) << "\"\n";
        } else {
            char hexbuf[16];
            std::snprintf(hexbuf, sizeof(hexbuf), "0x%04X", d.vid);
            std::cout << ",\n      \"vid\": \"" << hexbuf << "\"";
            std::snprintf(hexbuf, sizeof(hexbuf), "0x%04X", d.pid);
            std::cout << ",\n      \"pid\": \"" << hexbuf << "\"";
            std::snprintf(hexbuf, sizeof(hexbuf), "0x%04X", d.device_version);
            std::cout << ",\n      \"device_version\": \"" << hexbuf << "\"";
            std::snprintf(hexbuf, sizeof(hexbuf), "0x%04X", d.usage_page);
            std::cout << ",\n      \"usage_page\": \"" << hexbuf << "\"";
            std::snprintf(hexbuf, sizeof(hexbuf), "0x%04X", d.usage);
            std::cout << ",\n      \"usage\": \"" << hexbuf << "\"";
            std::cout << ",\n      \"input_length\": " << d.input_length
                      << ",\n      \"output_length\": " << d.output_length
                      << ",\n      \"manufacturer\": \"" << json_escape(d.manufacturer) << "\""
                      << ",\n      \"product\": \"" << json_escape(d.product) << "\"";
            if (is_command_interface(d)) print_model_fields(d, "      ", 1000);
            std::cout << "\n";
        }
        std::cout << "    }";
    }
    std::cout << (devs.empty() ? "]" : "\n  ]") << (trailing_comma ? ",\n" : "\n");
}

HidDeviceInfo find_vendor_hid(std::uint16_t vid, std::uint16_t pid, const std::string& explicit_path) {
    std::vector<HidDeviceInfo> matches;
    for (const auto& d : enumerate_hid(vid, pid)) {
        if (is_command_interface(d)) matches.push_back(d);
    }
    if (!explicit_path.empty()) {
        const std::string want = to_lower(explicit_path);
        for (const auto& d : matches) {
            if (to_lower(d.path) == want) return d;
        }
        throw ProtocolError("Requested --device path does not match a 65-byte vendor HID interface for target VID:PID");
    }
    if (matches.size() != 1) {
        char msg[128];
        std::snprintf(msg, sizeof(msg),
                      "Expected 1 vendor HID device for %04X:%04X, found %zu",
                      vid, pid, matches.size());
        throw ProtocolError(msg);
    }
    return matches[0];
}

// False if there is no valid application, e.g. after an interrupted flash.
bool cdboot_has_stock_app(HidDevice& dev, std::uint32_t timeout_ms) {
    try {
        const auto header = parse_cdboot_reply(cdboot_xfer(dev, make_packet(1, 5), timeout_ms), 1, 5);
        return is_stock_header(header.data(), kHeaderSize);
    } catch (const RejectedError&) {
        return false;
    }
}

std::uint32_t parse_model_id(const std::string& s) {
    const bool hex = s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    const std::string digits = hex ? s.substr(2) : s;
    const bool ok = !digits.empty() && digits.size() <= 10 &&
                    std::all_of(digits.begin(), digits.end(), [hex](unsigned char c) {
                        return hex ? std::isxdigit(c) != 0 : std::isdigit(c) != 0;
                    });
    const unsigned long long id = ok ? std::stoull(digits, nullptr, hex ? 16 : 10) : 0;
    if (id == 0 || id >= 0xFFFFFFFFull) {
        throw std::runtime_error("Invalid --model-id: " + s);
    }
    return static_cast<std::uint32_t>(id);
}

bool has_cdboot_device() {
    for (const auto& d : enumerate_hid(kCdbootVid, kCdbootPid)) {
        if (d.inspection_error.empty() && d.usage_page >= 0xFF00 && d.input_length == 65) {
            return true;
        }
    }
    return false;
}

std::string trigger_bootloader(std::uint32_t timeout_ms) {
    if (has_cdboot_device()) {
        return "already_in_cdboot";
    }

    try {
        via_jump_bootloader(timeout_ms);
        return "via_bootloader_jump";
    } catch (...) {
        // Not running open-sk61; try stock firmware (1EA7:0907)
    }

    const auto stock = find_vendor_hid(kCdbootVid, kStockAppPid, "");
    auto dev = open_hid_rw(stock.path);
    send_mode_switch(*dev, 2, timeout_ms);
    return "stock_cdboot_switch";
}

void ensure_cdboot_ready(std::uint32_t timeout_ms) {
    if (isp_state() != IspState::absent) {
        throw std::runtime_error("Keyboard is in ISP mode. Unplug and replug it, then try again");
    }
    const std::string action = trigger_bootloader(timeout_ms);
    if (action == "already_in_cdboot") return;

    std::cerr << "Entering CDBoot (" << action << ")...\n";
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        if (has_cdboot_device()) return;
    }
    throw ProtocolError("Timed out waiting for CDBoot (1EA7:0905) after bootloader jump");
}

struct CdbootSession {
    HidDeviceInfo info;
    std::unique_ptr<HidDevice> dev;
};

CdbootSession open_cdboot(const std::string& device_path, std::uint32_t timeout_ms) {
    if (device_path.empty()) {
        ensure_cdboot_ready(timeout_ms);
    }
    CdbootSession s;
    s.info = find_vendor_hid(kCdbootVid, kCdbootPid, device_path);
    s.dev = open_hid_rw(s.info.path);
    const auto attrs = s.dev->inspect();
    if (attrs.vid != kCdbootVid || attrs.pid != kCdbootPid || attrs.input_length != 65 || attrs.output_length != 65) {
        throw ProtocolError("Opened handle does not match CDBoot (1EA7:0905) 65-byte vendor HID");
    }
    return s;
}

// Erases the application, writes the new one with its records, verifies and reboots.
void write_firmware(
    CdbootSession& s,
    const std::vector<std::uint8_t>& payload,
    const ModelRecord& model,
    const std::array<std::uint8_t, kHeaderSize>& hdr,
    const std::array<std::uint8_t, kFinalSize>& final_record,
    bool reboot_app,
    std::uint32_t timeout_ms) {
    const std::uint32_t model_id = read_le32(model.data());
    std::cerr << "Model ID: " << model_id << " (keep this in case flashing is interrupted)\n";
    const auto packets = build_update_sequence(payload, model, &hdr, final_record);

    const std::size_t total = packets.size();
    for (std::size_t i = 0; i < total; ++i) {
        const auto reply = cdboot_xfer(*s.dev, packets[i].data, timeout_ms);
        parse_cdboot_reply(reply, packets[i].data[0], packets[i].data[1]);
        if (i == 0 || i + 1 == total || ((i + 1) % 50 == 0)) {
            std::cerr << "[" << (i + 1) << "/" << total << "] " << packets[i].label << "\n";
        }
    }

    const auto hdr_rb = parse_cdboot_reply(cdboot_xfer(*s.dev, make_packet(1, 5), timeout_ms), 1, 5);
    const auto fin_rb = parse_cdboot_reply(cdboot_xfer(*s.dev, make_packet(1, 6), timeout_ms), 1, 6);
    const auto mod_rb = parse_cdboot_reply(cdboot_xfer(*s.dev, make_packet(1, 8), timeout_ms), 1, 8);
    s.dev.reset();
    if (!std::equal(hdr.begin(), hdr.end(), hdr_rb.begin())) {
        throw ProtocolError("Header readback mismatch. Do not unplug the keyboard; run the command again");
    }
    if (!std::equal(model.begin(), model.end(), mod_rb.begin())) {
        throw ProtocolError("Model record readback mismatch: expected model ID " + std::to_string(model_id));
    }

    char pcrc[16], hcrc[16];
    std::snprintf(pcrc, sizeof(pcrc), "0x%04X", static_cast<unsigned>(read_le32(&hdr[16])));
    std::snprintf(hcrc, sizeof(hcrc), "0x%04X", static_cast<unsigned>(read_le32(&hdr[4])));
    std::cout << "{\n"
              << "  \"device\": \"" << json_escape(s.info.path) << "\",\n"
              << "  \"model_id\": " << model_id << ",\n"
              << "  \"payload_bytes\": " << payload.size() << ",\n"
              << "  \"payload_crc16\": \"" << pcrc << "\",\n"
              << "  \"header_crc16\": \"" << hcrc << "\",\n"
              << "  \"packets_sent\": " << total << ",\n"
              << "  \"readback_header_hex\": \"" << hex_encode(hdr_rb.data(), 32) << "\",\n"
              << "  \"readback_final_hex\": \"" << hex_encode(fin_rb.data(), 8) << "\",\n"
              << "  \"readback_model_hex\": \"" << hex_encode(mod_rb.data(), 8) << "\"";

    if (reboot_app) {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        auto rdev = open_hid_rw(s.info.path);
        send_mode_switch(*rdev, 1, timeout_ms);
    }
    std::cout << ",\n  \"reboot_sent\": " << (reboot_app ? "true" : "false") << "\n}\n";
}

// Anything but an explicit yes (including closed stdin) cancels.
void confirm_erase_stock() {
    std::cerr << "This keyboard still has its stock firmware, and flashing erases it for good.\n"
                 "To be able to go back, first make a backup with: sk61-tool dump stock.bin\n"
                 "Erase the stock firmware and continue? [y/N] " << std::flush;
    std::string answer;
    std::getline(std::cin, answer);
    answer = to_lower(answer);
    if (answer != "y" && answer != "yes") {
        throw std::runtime_error("Cancelled. Nothing was changed");
    }
}

constexpr const char* kNoDriverError =
    "The keyboard is in ISP mode, but Windows has no driver for it. In Device Manager, right-click the new "
    "unknown USB device (hardware ID USB\\VID_040B&PID_6821) > Update driver > Browse my computer > Let me "
    "pick > Universal Serial Bus devices > WinUsb Device. Then run this command again. Nothing was changed "
    "on the keyboard; unplug and replug it to go back to normal";

int dump_stock(const std::string& out_path, std::uint32_t timeout_ms) {
    if (std::filesystem::exists(out_path)) {
        throw std::runtime_error("File already exists, not overwriting it: " + out_path);
    }

    std::optional<ModelRecord> live_model;
    if (isp_state() == IspState::absent) {
        if (find_command_interface(kOpenViaVid, kOpenViaPid)) {
            throw std::runtime_error("This keyboard already runs open-sk61, so its stock firmware is gone");
        }
        auto info = find_command_interface(kCdbootVid, kStockAppPid);
        if (!info) info = find_command_interface(kCdbootVid, kCdbootPid);
        if (!info) throw std::runtime_error("No keyboard found (stock firmware or bootloader)");
        auto dev = open_hid_rw(info->path);
        live_model = read_model_record(*dev, timeout_ms);
        std::cerr << "Entering ISP mode...\n";
        send_mode_switch(*dev, 3, timeout_ms);
    }

    // Windows reports the device before its driver is bound, so keep waiting on no_driver too.
    IspState state = isp_state();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (state != IspState::ready && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        state = isp_state();
    }
    if (state == IspState::no_driver) throw std::runtime_error(kNoDriverError);
    if (state == IspState::absent) throw ProtocolError("Timed out waiting for ISP mode (040B:6821)");

    std::vector<std::uint8_t> flash;
    {
        auto isp = open_isp();
        std::cerr << "Reading flash (1/2)...\n";
        flash = read_main_flash(*isp, timeout_ms);
        std::cerr << "Reading flash (2/2)...\n";
        if (read_main_flash(*isp, timeout_ms) != flash) {
            throw ProtocolError("The two reads differ. Unplug and replug the keyboard, then try again");
        }
    }
    const auto img = parse_stock_dump(flash);
    if (live_model && *live_model != img.model) {
        throw ProtocolError("The dump's model ID does not match the keyboard's");
    }

    std::ofstream out(out_path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(flash.data()), static_cast<std::streamsize>(flash.size()));
    out.close();
    if (!out) throw std::runtime_error("Failed to write file: " + out_path);

    char pcrc[16];
    std::snprintf(pcrc, sizeof(pcrc), "0x%04X", static_cast<unsigned>(crc16(img.payload)));
    std::cout << "{\n"
              << "  \"file\": \"" << json_escape(out_path) << "\",\n"
              << "  \"bytes\": " << flash.size() << ",\n"
              << "  \"model_id\": " << read_le32(img.model.data()) << ",\n"
              << "  \"payload_bytes\": " << img.payload.size() << ",\n"
              << "  \"payload_crc16\": \"" << pcrc << "\",\n"
              << "  \"verified\": true\n}\n";
    std::cerr << "Backup saved. Unplug and replug the keyboard to go back to normal.\n";
    return 0;
}

void print_usage() {
    std::cerr
        << "open-sk61 helper tool (CDBoot flasher & VIA utility)\n\n"
        << "Usage:\n"
        << "  sk61-tool list\n"
        << "  sk61-tool info [--timeout-ms <ms>]\n"
        << "  sk61-tool bootloader [--timeout-ms <ms>]\n"
        << "  sk61-tool dump <stock.bin> [--timeout-ms <ms>]\n"
        << "  sk61-tool flash <sk61_via.bin> [--model-id <id>] [--no-reboot] [--device <path>] [--timeout-ms <ms>]\n"
        << "  sk61-tool restore <stock.bin> [--model-id <id>] [--no-reboot] [--device <path>] [--timeout-ms <ms>]\n";
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            print_usage();
            return 2;
        }
        const std::string cmd = argv[1];
        if (cmd == "-h" || cmd == "--help" || cmd == "help") {
            print_usage();
            return 0;
        }

        if (cmd == "list") {
            std::cout << "{\n";
            print_hid_list("open_via_1209_6159", enumerate_hid(kOpenViaVid, kOpenViaPid), true);
            print_hid_list("cdboot_1ea7_0905", enumerate_hid(kCdbootVid, kCdbootPid), true);
            print_hid_list("stock_app_1ea7_0907", enumerate_hid(kCdbootVid, kStockAppPid), false);
            std::cout << "}\n";
            return 0;
        }

        if (cmd == "info") {
            std::uint32_t timeout_ms = 2000;
            for (int i = 2; i < argc; ++i) {
                if (std::string(argv[i]) == "--timeout-ms" && i + 1 < argc) {
                    timeout_ms = static_cast<std::uint32_t>(std::stoul(argv[++i]));
                }
            }
            const auto via = find_command_interface(kOpenViaVid, kOpenViaPid);
            if (!via) {
                const auto cdboot = find_command_interface(kCdbootVid, kCdbootPid);
                const auto dev = cdboot ? cdboot : find_command_interface(kCdbootVid, kStockAppPid);
                if (!dev) {
                    throw std::runtime_error(isp_state() == IspState::absent
                        ? "No keyboard found (open-sk61, stock firmware or bootloader)"
                        : "Keyboard is in ISP mode. Unplug and replug it to go back to normal");
                }
                std::cout << "{\n"
                          << "  \"mode\": \"" << (cdboot ? "bootloader" : "stock") << "\",\n"
                          << "  \"path\": \"" << json_escape(dev->path) << "\"";
                print_model_fields(*dev, "  ", timeout_ms);
                std::cout << "\n}\n";
                return 0;
            }

            const auto r = via_get_info(timeout_ms);
            std::cout << "{\n"
                      << "  \"mode\": \"open-sk61\",\n"
                      << "  \"via_path\": \"" << json_escape(r.via_path) << "\",\n"
                      << "  \"protocol_version\": " << r.protocol_version << ",\n"
                      << "  \"uptime_ms\": " << r.uptime_ms << ",\n"
                      << "  \"firmware_version_hex\": \"" << hex_encode(r.firmware_version.data(), 4) << "\",\n"
                      << "  \"layer_count\": " << static_cast<int>(r.layer_count);
            print_model_fields(*via, "  ", timeout_ms);
            std::cout << "\n}\n";
            return 0;
        }

        if (cmd == "bootloader") {
            std::uint32_t timeout_ms = 2000;
            for (int i = 2; i < argc; ++i) {
                if (std::string(argv[i]) == "--timeout-ms" && i + 1 < argc) {
                    timeout_ms = static_cast<std::uint32_t>(std::stoul(argv[++i]));
                }
            }
            const std::string method = trigger_bootloader(timeout_ms);
            std::cout << "{\n  \"bootloader\": \"" << method << "\"\n}\n";
            return 0;
        }

        if (cmd == "dump") {
            if (argc < 3) throw std::runtime_error("dump requires <stock.bin>");
            std::uint32_t timeout_ms = 2000;
            for (int i = 3; i < argc; ++i) {
                const std::string a = argv[i];
                if (a == "--timeout-ms" && i + 1 < argc) timeout_ms = static_cast<std::uint32_t>(std::stoul(argv[++i]));
                else throw std::runtime_error("Unknown option: " + a);
            }
            return dump_stock(argv[2], timeout_ms);
        }

        if (cmd == "flash" || cmd == "restore") {
            const bool restore = cmd == "restore";
            if (argc < 3) throw std::runtime_error(restore ? "restore requires <stock.bin>" : "flash requires <sk61_via.bin>");
            const std::string bin_path = argv[2];
            std::string device_path;
            std::optional<std::uint32_t> requested_model;
            bool reboot_app = true;
            std::uint32_t timeout_ms = 4000;
            for (int i = 3; i < argc; ++i) {
                const std::string a = argv[i];
                if (a == "--no-reboot") reboot_app = false;
                else if (a == "--device" && i + 1 < argc) device_path = argv[++i];
                else if (a == "--model-id" && i + 1 < argc) requested_model = parse_model_id(argv[++i]);
                else if (a == "--timeout-ms" && i + 1 < argc) timeout_ms = static_cast<std::uint32_t>(std::stoul(argv[++i]));
                else throw std::runtime_error("Unknown option: " + a);
            }

            const auto file = read_file_bytes(bin_path);
            if (restore) {
                const auto img = parse_stock_dump(file);
                auto s = open_cdboot(device_path, timeout_ms);
                const std::uint32_t id = read_le32(img.model.data());
                const auto stored = read_model_record(*s.dev, timeout_ms);
                if (stored && *stored != img.model && requested_model != id) {
                    throw ProtocolError(
                        "This dump is from model " + std::to_string(id) + ", but the keyboard is model " +
                        std::to_string(read_le32(stored->data())) +
                        ". Nothing was written; unplug and replug to leave the bootloader");
                }
                write_firmware(s, img.payload, img.model, img.header, img.final_record, reboot_app, timeout_ms);
                return 0;
            }

            const auto hdr = build_header(file);
            // Ask before leaving the stock firmware, so cancelling needs no replug.
            const bool confirmed = device_path.empty() && find_command_interface(kCdbootVid, kStockAppPid).has_value();
            if (confirmed) confirm_erase_stock();
            auto s = open_cdboot(device_path, timeout_ms);
            if (!confirmed && cdboot_has_stock_app(*s.dev, timeout_ms)) confirm_erase_stock();
            // The header erase takes the model record with it, so read it first and write it back.
            const auto model = choose_model_record(read_model_record(*s.dev, timeout_ms), requested_model);
            write_firmware(s, file, model, hdr, default_final_record(), reboot_app, timeout_ms);
            return 0;
        }

        std::cerr << "Unknown command: " << cmd << "\n";
        print_usage();
        return 2;
    } catch (const std::exception& exc) {
        std::cerr << "Error: " << exc.what() << "\n";
        return 1;
    }
}
