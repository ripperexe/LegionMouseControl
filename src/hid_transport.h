#pragma once
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

namespace m410 {

struct HidTarget {
    std::wstring path;
    uint16_t vid = 0;
    uint16_t pid = 0;
    bool is_cable = false; // true = 17EF:6197, false = 17EF:6198
    uint8_t chunk_size() const { return is_cable ? 0x38 : 0x18; }
};

class HidDevice {
public:
    HidDevice() = default;
    ~HidDevice();
    HidDevice(const HidDevice&) = delete;
    HidDevice& operator=(const HidDevice&) = delete;

    bool open(const std::wstring& path);
    void close();
    bool is_open() const { return handle_ != INVALID_HANDLE_VALUE; }

    // Writes exactly 64 bytes (Report ID 0x04 in byte[0]).
    bool write_report(const uint8_t* data, size_t len, DWORD timeout_ms = 500);

    // Reads up to `len` bytes with overlapped timeout. Returns bytes read or -1 on error, 0 on timeout.
    int read_report(uint8_t* out, size_t len, DWORD timeout_ms = 200);

    // Enumerate matching Lenovo Legion M410 control interfaces (cable preferred before receiver).
    static std::vector<HidTarget> enumerate_m410();

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

} // namespace m410
