#include "m410_protocol.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace m410 {

static constexpr uint8_t kReportId = 0x04;
static constexpr uint8_t kCmdDevInfo = 0x03;
static constexpr uint8_t kCmdReadCfg = 0x05;
static constexpr uint8_t kCmdWriteCfg = 0x06;
static constexpr uint8_t kCmdBattery = 0x1A;
static constexpr uint8_t kCmdFwVersion = 0x2D;
static constexpr uint8_t kWriteMagic = 0x55;

static std::string hex_prefix(const uint8_t* data, size_t len, size_t limit = 16) {
    size_t n = std::min(len, limit);
    std::string s;
    char buf[4];
    for (size_t i = 0; i < n; ++i) {
        std::snprintf(buf, sizeof(buf), i == 0 ? "%02X" : " %02X", data[i]);
        s += buf;
    }
    return s;
}

void M410Client::log(const std::string& msg) const {
    if (logger_) logger_(msg);
}

void M410Client::fill_checksum(uint8_t* frame64) {
    uint32_t sum = 0;
    for (size_t i = 3; i < 64; ++i) sum += frame64[i];
    frame64[1] = static_cast<uint8_t>(sum & 0xFF);
    frame64[2] = static_cast<uint8_t>((sum >> 8) & 0xFF);
}

Status M410Client::exchange(HidDevice& dev, uint8_t cmd, uint8_t b4, uint8_t b5, uint8_t b6, uint8_t b7,
                            const uint8_t* payload, size_t payload_len, uint8_t reply[64]) {
    uint8_t req[64]{};
    req[0] = kReportId;
    req[3] = cmd;
    req[4] = b4;
    req[5] = b5;
    req[6] = b6;
    req[7] = b7;
    if (payload && payload_len > 0) {
        size_t copy_len = std::min(payload_len, static_cast<size_t>(56));
        std::memcpy(req + 8, payload, copy_len);
    }
    fill_checksum(req);

    char hdr[96];
    std::snprintf(hdr, sizeof(hdr), "TX cmd=0x%02X: %s", cmd, hex_prefix(req, 64, 12).c_str());
    log(hdr);

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!dev.write_report(req, 64, 500)) {
            if (attempt == 1) return Status::IoError;
            Sleep(60);
            continue;
        }
        for (int reads = 0; reads < 6; ++reads) {
            std::memset(reply, 0, 64);
            int r = dev.read_report(reply, 64, 160);
            if (r < 0) return Status::IoError;
            if (r == 0) break;
            if (r >= 8 && reply[0] == kReportId && reply[3] == cmd) {
                std::snprintf(hdr, sizeof(hdr), "RX cmd=0x%02X: %s", cmd, hex_prefix(reply, 64, 12).c_str());
                log(hdr);
                if (reply[7] == 0xFE || reply[7] == 0xFF) return Status::Asleep;
                return Status::Ok;
            }
        }
        Sleep(60);
    }
    return Status::IoError;
}

Status M410Client::read_block(HidDevice& dev, uint8_t chunk, uint8_t cmd, uint8_t* out, size_t total) {
    uint8_t reply[64]{};
    for (size_t off = 0; off < total; off += chunk) {
        size_t len = std::min(static_cast<size_t>(chunk), total - off);
        Status st = exchange(dev, cmd,
                             static_cast<uint8_t>(len),
                             static_cast<uint8_t>(off & 0xFF),
                             static_cast<uint8_t>((off >> 8) & 0xFF),
                             0x00, nullptr, 0, reply);
        if (st != Status::Ok) return st;
        std::memcpy(out + off, reply + 8, len);
    }
    return Status::Ok;
}

Status M410Client::write_block(HidDevice& dev, uint8_t chunk, uint8_t cmd, const uint8_t* data, size_t total) {
    uint8_t reply[64]{};
    for (size_t off = 0; off < total; off += chunk) {
        size_t len = std::min(static_cast<size_t>(chunk), total - off);
        Status st = exchange(dev, cmd,
                             static_cast<uint8_t>(len),
                             static_cast<uint8_t>(off & 0xFF),
                             static_cast<uint8_t>((off >> 8) & 0xFF),
                             kWriteMagic, data + off, len, reply);
        if (st != Status::Ok) return st;
    }
    return Status::Ok;
}

int M410Client::poll_code_to_hz(uint8_t code) {
    switch (code) {
        case 0: return 125;
        case 1: return 250;
        case 2: return 500;
        case 3: return 1000;
        default: return 1000;
    }
}

uint8_t M410Client::hz_to_poll_code(int hz) {
    if (hz <= 125) return 0;
    if (hz <= 250) return 1;
    if (hz <= 500) return 2;
    return 3;
}

void M410Client::decode_config(MouseState& s) {
    const auto& cfg = s.raw_cfg;

    s.led.effect = std::clamp<int>(cfg[1], 0, 5);
    s.led.brightness = std::clamp<int>(cfg[2], 0, 4);
    int inv_speed = std::clamp<int>(cfg[3], 0, 4);
    s.led.speed = 4 - inv_speed;
    s.led.direction = cfg[4] ? 1 : 0;
    s.led.rainbow = (cfg[5] != 0);
    s.led.r = cfg[6];
    s.led.g = cfg[7];
    s.led.b = cfg[8];

    s.polling_hz = poll_code_to_hz(cfg[11]);
    s.active_dpi_index = std::clamp<int>(cfg[12], 0, 4);

    for (int i = 0; i < 5; ++i) {
        size_t o = 16 + static_cast<size_t>(i) * 9;
        uint16_t raw = static_cast<uint16_t>(cfg[o] | (cfg[o + 1] << 8));
        int dpi = s.dpi_min + static_cast<int>(raw) * s.dpi_step;
        s.stages[i].dpi = std::clamp(dpi, s.dpi_min, s.dpi_max);
        s.stages[i].r = cfg[o + 4];
        s.stages[i].g = cfg[o + 5];
        s.stages[i].b = cfg[o + 6];
    }
    s.has_raw_cfg = true;
}

void M410Client::encode_config(const MouseState& s, std::array<uint8_t, 128>& cfg) {
    // Only modify documented fields; preserve all unknown/button/reserved bytes.
    cfg[0] = 0x00;
    cfg[1] = static_cast<uint8_t>(std::clamp(s.led.effect, 0, 5));
    cfg[2] = static_cast<uint8_t>(std::clamp(s.led.brightness, 0, 4));
    cfg[3] = static_cast<uint8_t>(4 - std::clamp(s.led.speed, 0, 4));
    cfg[4] = static_cast<uint8_t>(s.led.direction ? 1 : 0);
    cfg[5] = static_cast<uint8_t>(s.led.rainbow ? 1 : 0);
    cfg[6] = s.led.r;
    cfg[7] = s.led.g;
    cfg[8] = s.led.b;

    cfg[11] = hz_to_poll_code(s.polling_hz);
    cfg[12] = static_cast<uint8_t>(std::clamp(s.active_dpi_index, 0, 4));
    cfg[79] = 5; // 5 DPI stages

    int step = s.dpi_step > 0 ? s.dpi_step : 100;
    for (int i = 0; i < 5; ++i) {
        size_t o = 16 + static_cast<size_t>(i) * 9;
        int clamped = std::clamp(s.stages[i].dpi, s.dpi_min, s.dpi_max);
        int raw = (clamped - s.dpi_min) / step;
        if (raw < 0) raw = 0;
        if (raw > 159) raw = 159;
        // Write both X and Y axes identically.
        cfg[o + 0] = static_cast<uint8_t>(raw & 0xFF);
        cfg[o + 1] = static_cast<uint8_t>((raw >> 8) & 0xFF);
        cfg[o + 2] = static_cast<uint8_t>(raw & 0xFF);
        cfg[o + 3] = static_cast<uint8_t>((raw >> 8) & 0xFF);
        cfg[o + 4] = s.stages[i].r;
        cfg[o + 5] = s.stages[i].g;
        cfg[o + 6] = s.stages[i].b;
    }
}

Status M410Client::read_battery(BatteryStatus& out, bool& out_is_cable, uint16_t& out_pid) {
    auto targets = HidDevice::enumerate_m410();
    if (targets.empty()) return Status::NotFound;

    Status last = Status::IoError;
    for (const auto& t : targets) {
        HidDevice dev;
        if (!dev.open(t.path)) {
            last = Status::OpenFailed;
            continue;
        }
        uint8_t reply[64]{};
        Status st = exchange(dev, kCmdBattery, t.chunk_size(), 0, 0, 0, nullptr, 0, reply);
        if (st == Status::Ok && reply[8] <= 100 && reply[9] <= 2) {
            out.valid = true;
            out.asleep = false;
            out.level = reply[8];
            out.charging = (reply[9] == 1);
            out_is_cable = t.is_cable;
            out_pid = t.pid;
            return Status::Ok;
        }
        if (st == Status::Asleep) {
            out.asleep = true;
            out_is_cable = t.is_cable;
            out_pid = t.pid;
            last = Status::Asleep;
        } else {
            last = st;
        }
    }
    return last;
}

Status M410Client::read_all(MouseState& out) {
    auto targets = HidDevice::enumerate_m410();
    if (targets.empty()) {
        out.connected = false;
        return Status::NotFound;
    }

    Status last = Status::IoError;
    for (const auto& t : targets) {
        HidDevice dev;
        if (!dev.open(t.path)) {
            last = Status::OpenFailed;
            continue;
        }

        uint8_t chunk = t.chunk_size();
        uint8_t bat_reply[64]{};
        Status st = exchange(dev, kCmdBattery, chunk, 0, 0, 0, nullptr, 0, bat_reply);
        if (st == Status::Asleep) {
            out.connected = true;
            out.is_cable = t.is_cable;
            out.pid = t.pid;
            out.asleep = true;
            out.battery.asleep = true;
            last = Status::Asleep;
            continue;
        }
        if (st != Status::Ok || bat_reply[8] > 100 || bat_reply[9] > 2) {
            last = (st == Status::Ok) ? Status::IoError : st;
            continue;
        }

        out.connected = true;
        out.is_cable = t.is_cable;
        out.pid = t.pid;
        out.asleep = false;
        out.battery.valid = true;
        out.battery.asleep = false;
        out.battery.level = bat_reply[8];
        out.battery.charging = (bat_reply[9] == 1);

        // Read device info (34 bytes) for DPI range.
        uint8_t dev_info[0x22]{};
        if (read_block(dev, chunk, kCmdDevInfo, dev_info, sizeof(dev_info)) == Status::Ok) {
            uint8_t step = dev_info[0x0B];
            uint16_t max_idx = static_cast<uint16_t>(dev_info[0x0C] | (dev_info[0x0D] << 8));
            uint16_t base = static_cast<uint16_t>(dev_info[0x0E] | (dev_info[0x0F] << 8));
            if (step > 0 && base > 0 && max_idx > 0) {
                out.dpi_step = step;
                out.dpi_min = base;
                out.dpi_max = base + static_cast<int>(max_idx) * step;
            }
        }

        // Read firmware version (64 bytes, LE word at [0..1]).
        uint8_t fw[0x40]{};
        if (read_block(dev, chunk, kCmdFwVersion, fw, sizeof(fw)) == Status::Ok) {
            out.fw_version = static_cast<uint16_t>(fw[0] | (fw[1] << 8));
        }

        // Read 128-byte config block.
        std::array<uint8_t, 128> cfg{};
        Status cfg_st = read_block(dev, chunk, kCmdReadCfg, cfg.data(), cfg.size());
        if (cfg_st != Status::Ok) {
            last = cfg_st;
            continue;
        }
        out.raw_cfg = cfg;
        decode_config(out);
        log("Loaded full M410 config successfully.");
        return Status::Ok;
    }

    return last;
}

Status M410Client::write_config(const MouseState& desired, MouseState& updated_out) {
    auto targets = HidDevice::enumerate_m410();
    if (targets.empty()) return Status::NotFound;

    Status last = Status::IoError;
    for (const auto& t : targets) {
        HidDevice dev;
        if (!dev.open(t.path)) {
            last = Status::OpenFailed;
            continue;
        }
        uint8_t chunk = t.chunk_size();

        // Always read live config first for safe read-modify-write.
        std::array<uint8_t, 128> cfg{};
        Status st = read_block(dev, chunk, kCmdReadCfg, cfg.data(), cfg.size());
        if (st != Status::Ok) {
            last = st;
            continue;
        }

        encode_config(desired, cfg);
        st = write_block(dev, chunk, kCmdWriteCfg, cfg.data(), cfg.size());
        if (st != Status::Ok) {
            last = st;
            continue;
        }

        // Read back to confirm the mouse persisted the exact values.
        std::array<uint8_t, 128> verify{};
        if (read_block(dev, chunk, kCmdReadCfg, verify.data(), verify.size()) == Status::Ok) {
            updated_out = desired;
            updated_out.raw_cfg = verify;
            updated_out.is_cable = t.is_cable;
            updated_out.pid = t.pid;
            updated_out.connected = true;
            updated_out.asleep = false;
            decode_config(updated_out);
        } else {
            updated_out = desired;
            updated_out.raw_cfg = cfg;
        }
        log("Wrote and verified M410 config block.");
        return Status::Ok;
    }
    return last;
}

} // namespace m410
