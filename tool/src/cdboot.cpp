#include "cdboot.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace sk61 {

std::uint16_t read_le16(const std::uint8_t* p) {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t read_le32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

void write_le16(std::uint8_t* p, std::uint16_t v) {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
}

void write_le32(std::uint8_t* p, std::uint32_t v) {
    p[0] = static_cast<std::uint8_t>(v & 0xFFu);
    p[1] = static_cast<std::uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<std::uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<std::uint8_t>((v >> 24) & 0xFFu);
}

std::uint16_t crc16(const std::uint8_t* data, std::size_t len) {
    std::uint16_t value = 0xFFFFu;
    for (std::size_t i = 0; i < len; ++i) {
        value ^= static_cast<std::uint16_t>(data[i]) << 8;
        for (int b = 0; b < 8; ++b) {
            if (value & 0x8000u) {
                value = static_cast<std::uint16_t>((value << 1) ^ 0x1021u);
            } else {
                value = static_cast<std::uint16_t>(value << 1);
            }
        }
    }
    return value;
}

std::uint16_t crc16(const std::vector<std::uint8_t>& data) {
    return crc16(data.data(), data.size());
}

std::string hex_encode(const std::uint8_t* data, std::size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(len * 2);
    for (std::size_t i = 0; i < len; ++i) {
        out.push_back(kHex[(data[i] >> 4) & 0x0Fu]);
        out.push_back(kHex[data[i] & 0x0Fu]);
    }
    return out;
}

std::array<std::uint8_t, kHeaderSize> default_header_template() {
    return {
        0x31, 0x76, 0x49, 0x42, 0x72, 0xe1, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x89, 0xcc, 0x00, 0x00,
        0xcf, 0xcd, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    };
}

// Unix timestamp (2020-09-06), FF FF, CRC-16 of the first 6 bytes, FF padding.
// Nothing board-specific, so the existing record does not need preserving.
std::array<std::uint8_t, kFinalSize> default_final_record() {
    std::array<std::uint8_t, kFinalSize> rec{};
    rec.fill(0xFFu);
    const std::uint8_t head[8] = {0xf3, 0x91, 0x54, 0x5f, 0xff, 0xff, 0xad, 0x0d};
    std::memcpy(rec.data(), head, sizeof(head));
    return rec;
}

ModelRecord make_model_record(std::uint32_t model_id) {
    ModelRecord rec{};
    write_le32(&rec[0], model_id);
    write_le16(&rec[4], 0xFFFFu);
    write_le16(&rec[6], crc16(rec.data(), 6));
    return rec;
}

bool model_record_valid(const ModelRecord& record) {
    const std::uint32_t id = read_le32(record.data());
    return id != 0u && id != 0xFFFFFFFFu && crc16(record.data(), 6) == read_le16(&record[6]);
}

bool model_supported(std::uint32_t model_id) {
    return std::find(kSupportedModelIds.begin(), kSupportedModelIds.end(), model_id) != kSupportedModelIds.end();
}

ModelRecord choose_model_record(
    const std::optional<ModelRecord>& stored,
    std::optional<std::uint32_t> requested) {
    if (!stored) {
        if (!requested) {
            throw ProtocolError(
                "Keyboard has no valid model ID (possibly an interrupted flash). Nothing was written. "
                "Pass its original ID with --model-id <id>");
        }
        return make_model_record(*requested);
    }

    const std::uint32_t id = read_le32(stored->data());
    if (requested && *requested != id) {
        throw ProtocolError(
            "--model-id " + std::to_string(*requested) + " does not match the keyboard's model ID " +
            std::to_string(id) + ". Nothing was written; unplug and replug to leave the bootloader");
    }
    if (!requested && !model_supported(id)) {
        throw ProtocolError(
            "Unsupported model ID " + std::to_string(id) +
            ": the board may be wired differently. Nothing was written; unplug and replug to leave the "
            "bootloader. To flash anyway at your own risk, pass --model-id " + std::to_string(id));
    }
    return *stored;
}

std::array<std::uint8_t, kHeaderSize> build_header(
    const std::vector<std::uint8_t>& payload,
    const std::array<std::uint8_t, kHeaderSize>& tmpl) {
    if (payload.size() < 12 || payload.size() > kMaxAppSize) {
        throw ProtocolError("Application payload size out of range [12, 53760]");
    }
    if (read_le32(tmpl.data()) != kAppMagic) {
        throw ProtocolError("Invalid header template magic");
    }
    const std::uint32_t first_word = read_le32(payload.data());
    if (first_word == 0x00000000u || first_word == 0xFFFFFFFFu) {
        throw ProtocolError("Invalid first instruction word at 0x2A00");
    }

    auto hdr = tmpl;
    write_le32(&hdr[0], kAppMagic);
    write_le32(&hdr[4], 0u);
    write_le32(&hdr[12], static_cast<std::uint32_t>(payload.size()));
    write_le32(&hdr[16], crc16(payload));
    write_le32(&hdr[4], crc16(hdr.data(), hdr.size()));
    return hdr;
}

HeaderCheck verify_header(const std::uint8_t* header, std::size_t len) {
    HeaderCheck res{};
    if (len != kHeaderSize) return res;
    const std::uint32_t magic      = read_le32(&header[0]);
    const std::uint32_t stored_crc = read_le32(&header[4]);
    res.payload_len = read_le32(&header[12]);
    res.payload_crc = read_le32(&header[16]);
    if (magic != kAppMagic) return res;

    std::array<std::uint8_t, kHeaderSize> check{};
    std::memcpy(check.data(), header, kHeaderSize);
    write_le32(&check[4], 0u);
    res.valid = (crc16(check.data(), check.size()) == stored_crc);
    return res;
}

bool is_stock_header(const std::uint8_t* header, std::size_t len) {
    // Word 2 is a build timestamp in stock images; the default template has a fixed value.
    return verify_header(header, len).valid && read_le32(&header[8]) != read_le32(&default_header_template()[8]);
}

std::array<std::uint8_t, 64> make_packet(
    std::uint8_t cmd,
    std::uint8_t subcmd,
    std::uint8_t p2,
    std::uint8_t p3,
    std::uint8_t p4,
    std::uint8_t p5,
    const std::uint8_t* payload,
    std::size_t payload_len) {
    if (payload_len > 56) {
        throw ProtocolError("CDBoot packet payload exceeds 56 bytes");
    }
    std::array<std::uint8_t, 64> pkt{};
    pkt[0] = cmd;
    pkt[1] = subcmd;
    pkt[2] = p2;
    pkt[3] = p3;
    pkt[4] = p4;
    pkt[5] = p5;
    if (payload && payload_len > 0) {
        std::memcpy(&pkt[8], payload, payload_len);
    }
    write_le16(&pkt[6], crc16(pkt.data(), pkt.size()));
    return pkt;
}

std::array<std::uint8_t, 56> parse_cdboot_reply(
    const std::array<std::uint8_t, 64>& pkt,
    std::uint8_t cmd,
    std::uint8_t subcmd) {
    const std::uint16_t expected_crc = read_le16(&pkt[6]);
    auto check = pkt;
    check[6] = 0;
    check[7] = 0;
    if (crc16(check.data(), check.size()) != expected_crc) {
        throw ProtocolError("CDBoot reply CRC-16 mismatch");
    }
    if (pkt[0] != cmd || pkt[1] != subcmd) {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "CDBoot reply mismatch: expected (0x%02x, 0x%02x), got (0x%02x, 0x%02x)",
                      cmd, subcmd, pkt[0], pkt[1]);
        throw ProtocolError(buf);
    }
    if (pkt[2] != 1) {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "CDBoot rejected (0x%02x, 0x%02x) with status=%u",
                      cmd, subcmd, pkt[2]);
        throw RejectedError(buf);
    }
    std::array<std::uint8_t, 56> out{};
    std::memcpy(out.data(), &pkt[8], out.size());
    return out;
}

std::vector<NamedPacket> build_update_sequence(
    const std::vector<std::uint8_t>& payload,
    const ModelRecord& model_record,
    const std::array<std::uint8_t, kHeaderSize>* header_override,
    const std::array<std::uint8_t, kFinalSize>& final_record) {
    const auto hdr = header_override ? *header_override : build_header(payload);
    const auto hc = verify_header(hdr.data(), hdr.size());
    if (!hc.valid || hc.payload_len != payload.size() || hc.payload_crc != crc16(payload)) {
        throw ProtocolError("Header does not match payload");
    }
    if (!model_record_valid(model_record)) {
        throw ProtocolError("Model record invalid");
    }

    std::vector<std::uint8_t> padded = payload;
    while (padded.size() % 4 != 0) padded.push_back(0xFFu);
    if (kAppEntry + padded.size() > kAppLimit) {
        throw ProtocolError("Padded payload exceeds 0xFC00 limit");
    }

    std::vector<NamedPacket> packets;
    packets.push_back({"header_erase", make_packet(0x02, 0x01, 0, 0, 0, 0, hdr.data(), hdr.size())});

    for (std::size_t off = 0; off < padded.size(); off += kChunkMax) {
        const std::size_t len = std::min(kChunkMax, padded.size() - off);
        char lbl[32];
        std::snprintf(lbl, sizeof(lbl), "chunk_0x%04zx", off);
        packets.push_back({
            lbl,
            make_packet(
                0x02,
                0x02,
                static_cast<std::uint8_t>(off & 0xFFu),
                static_cast<std::uint8_t>((off >> 8) & 0xFFu),
                static_cast<std::uint8_t>((off >> 16) & 0xFFu),
                static_cast<std::uint8_t>(len),
                &padded[off],
                len),
        });
    }

    packets.push_back({"finalize", make_packet(0x02, 0x03, 0, 0, 0, 0, final_record.data(), final_record.size())});
    packets.push_back({"model", make_packet(0x02, 0x05, 0, 0, 0, 0, model_record.data(), model_record.size())});
    return packets;
}

}  // namespace sk61
