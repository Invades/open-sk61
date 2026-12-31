#include "cdboot.hpp"
#include "hid.hpp"
#include "via.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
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
    std::array<std::uint8_t, 65> tx{};
    tx[0] = 0x00;
    const auto pkt = make_packet(3, 2);
    std::memcpy(&tx[1], pkt.data(), 64);
    dev->write(tx.data(), tx.size(), timeout_ms);
    return "stock_cdboot_switch";
}

void ensure_cdboot_ready(std::uint32_t timeout_ms) {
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

void print_usage() {
    std::cerr
        << "open-sk61 helper tool (CDBoot flasher & VIA utility)\n\n"
        << "Usage:\n"
        << "  sk61-tool list\n"
        << "  sk61-tool info [--timeout-ms <ms>]\n"
        << "  sk61-tool bootloader [--timeout-ms <ms>]\n"
        << "  sk61-tool flash <sk61_via.bin> [--model-id <id>] [--no-reboot] [--device <path>] [--timeout-ms <ms>]\n";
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
            const auto find_command_interface = [](std::uint16_t vid, std::uint16_t pid) -> std::optional<HidDeviceInfo> {
                for (const auto& d : enumerate_hid(vid, pid)) {
                    if (is_command_interface(d)) return d;
                }
                return std::nullopt;
            };
            const auto via = find_command_interface(kOpenViaVid, kOpenViaPid);
            if (!via) {
                const auto cdboot = find_command_interface(kCdbootVid, kCdbootPid);
                const auto dev = cdboot ? cdboot : find_command_interface(kCdbootVid, kStockAppPid);
                if (!dev) throw std::runtime_error("No keyboard found (open-sk61, stock firmware or bootloader)");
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

        if (cmd == "flash") {
            if (argc < 3) throw std::runtime_error("flash requires <sk61_via.bin>");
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

            const auto payload = read_file_bytes(bin_path);
            const auto hdr = build_header(payload);

            if (device_path.empty()) {
                ensure_cdboot_ready(timeout_ms);
            }

            const auto dev_info = find_vendor_hid(kCdbootVid, kCdbootPid, device_path);
            auto dev = open_hid_rw(dev_info.path);
            const auto attrs = dev->inspect();
            if (attrs.vid != kCdbootVid || attrs.pid != kCdbootPid || attrs.input_length != 65 || attrs.output_length != 65) {
                throw ProtocolError("Opened handle does not match CDBoot (1EA7:0905) 65-byte vendor HID");
            }

            // The header erase may take the model record with it, so read it first and write it back.
            const auto model = choose_model_record(read_model_record(*dev, timeout_ms), requested_model);
            const std::uint32_t model_id = read_le32(model.data());
            std::cerr << "Model ID: " << model_id << " (keep this in case flashing is interrupted)\n";
            const auto packets = build_update_sequence(payload, model, &hdr);

            const std::size_t total = packets.size();
            for (std::size_t i = 0; i < total; ++i) {
                const auto reply = cdboot_xfer(*dev, packets[i].data, timeout_ms);
                parse_cdboot_reply(reply, packets[i].data[0], packets[i].data[1]);
                if (i == 0 || i + 1 == total || ((i + 1) % 50 == 0)) {
                    std::cerr << "[" << (i + 1) << "/" << total << "] " << packets[i].label << "\n";
                }
            }

            const auto hdr_rb = parse_cdboot_reply(cdboot_xfer(*dev, make_packet(1, 5), timeout_ms), 1, 5);
            const auto fin_rb = parse_cdboot_reply(cdboot_xfer(*dev, make_packet(1, 6), timeout_ms), 1, 6);
            const auto mod_rb = parse_cdboot_reply(cdboot_xfer(*dev, make_packet(1, 8), timeout_ms), 1, 8);
            dev.reset();
            if (!std::equal(model.begin(), model.end(), mod_rb.begin())) {
                throw ProtocolError("Model record readback mismatch: expected model ID " + std::to_string(model_id));
            }

            char pcrc[16], hcrc[16];
            std::snprintf(pcrc, sizeof(pcrc), "0x%04X", static_cast<unsigned>(read_le32(&hdr[16])));
            std::snprintf(hcrc, sizeof(hcrc), "0x%04X", static_cast<unsigned>(read_le32(&hdr[4])));
            std::cout << "{\n"
                      << "  \"device\": \"" << json_escape(dev_info.path) << "\",\n"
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
                auto rdev = open_hid_rw(dev_info.path);
                const auto rhdr = parse_cdboot_reply(cdboot_xfer(*rdev, make_packet(1, 5), timeout_ms), 1, 5);
                const auto hc = verify_header(rhdr.data(), kHeaderSize);
                if (!hc.valid) {
                    throw ProtocolError("Refusing to reboot: flash header failed readback verification");
                }
                std::array<std::uint8_t, 65> tx{};
                tx[0] = 0x00;
                const auto rpkt = make_packet(3, 1);
                std::memcpy(&tx[1], rpkt.data(), 64);
                rdev->write(tx.data(), tx.size(), timeout_ms);
                std::cout << ",\n  \"reboot_sent\": true\n";
            } else {
                std::cout << ",\n  \"reboot_sent\": false\n";
            }
            std::cout << "}\n";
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
