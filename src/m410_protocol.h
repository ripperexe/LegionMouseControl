#pragma once
#include "hid_transport.h"
#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace m410 {

struct DpiStage {
    int dpi = 800; // 100..16000 step 100
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;
};

struct LedSettings {
    int effect = 0;     // 0=Wave, 1=Static, 2=Breathing, 3=Neon, 4=Dynamic, 5=Off
    int brightness = 2; // 0..4
    int speed = 2;      // 0..4 (stored inverted as 4 - speed)
    int direction = 0;  // 0..1
    bool rainbow = false;
    uint8_t r = 255;
    uint8_t g = 0;
    uint8_t b = 255;
};

struct BatteryStatus {
    bool valid = false;
    bool asleep = false;
    int level = 0; // 0..100
    bool charging = false;
};

struct MouseState {
    bool connected = false;
    bool is_cable = false;
    bool asleep = false;
    uint16_t pid = 0;

    BatteryStatus battery;
    uint16_t fw_version = 0; // e.g. 0x0132 -> v1.32

    int dpi_min = 100;
    int dpi_max = 16000;
    int dpi_step = 100;

    int active_dpi_index = 0; // 0..4
    std::array<DpiStage, 5> stages{};
    int polling_hz = 1000; // 125, 250, 500, 1000
    LedSettings led{};

    // Raw 128-byte config snapshot preserved for safe read-modify-write.
    std::array<uint8_t, 128> raw_cfg{};
    bool has_raw_cfg = false;
};

enum class Status {
    Ok,
    NotFound,
    OpenFailed,
    Asleep,
    IoError
};

using LogCallback = std::function<void(const std::string&)>;

class M410Client {
public:
    void set_logger(LogCallback cb) { logger_ = std::move(cb); }

    Status read_all(MouseState& out);
    Status read_battery(BatteryStatus& out, bool& out_is_cable, uint16_t& out_pid);
    Status write_config(const MouseState& desired, MouseState& updated_out);

private:
    LogCallback logger_;

    void log(const std::string& msg) const;
    static void fill_checksum(uint8_t* frame64);
    Status exchange(HidDevice& dev, uint8_t cmd, uint8_t b4, uint8_t b5, uint8_t b6, uint8_t b7,
                    const uint8_t* payload, size_t payload_len, uint8_t reply[64]);
    Status read_block(HidDevice& dev, uint8_t chunk, uint8_t cmd, uint8_t* out, size_t total);
    Status write_block(HidDevice& dev, uint8_t chunk, uint8_t cmd, const uint8_t* data, size_t total);
    static void decode_config(MouseState& s);
    static void encode_config(const MouseState& s, std::array<uint8_t, 128>& cfg);
    static int poll_code_to_hz(uint8_t code);
    static uint8_t hz_to_poll_code(int hz);
};

} // namespace m410
