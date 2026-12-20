#include "hid_transport.h"

#include <setupapi.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <algorithm>
#include <cwctype>

namespace m410 {

static constexpr uint16_t kLenovoVid = 0x17EF;
static constexpr uint16_t kCablePid = 0x6197;
static constexpr uint16_t kReceiverPid = 0x6198;
static constexpr uint16_t kUsagePage = 0xFF1C;
static constexpr uint16_t kUsage = 0x0092;

HidDevice::~HidDevice() {
    close();
}

bool HidDevice::open(const std::wstring& path) {
    close();
    handle_ = CreateFileW(
        path.c_str(),
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED,
        nullptr);
    return handle_ != INVALID_HANDLE_VALUE;
}

void HidDevice::close() {
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_);
        handle_ = INVALID_HANDLE_VALUE;
    }
}

bool HidDevice::write_report(const uint8_t* data, size_t len, DWORD timeout_ms) {
    if (!is_open()) return false;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return false;

    DWORD written = 0;
    BOOL ok = WriteFile(handle_, data, static_cast<DWORD>(len), &written, &ov);
    if (!ok) {
        DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) {
            CloseHandle(ov.hEvent);
            return false;
        }
        DWORD wait = WaitForSingleObject(ov.hEvent, timeout_ms);
        if (wait != WAIT_OBJECT_0) {
            CancelIoEx(handle_, &ov);
            GetOverlappedResult(handle_, &ov, &written, TRUE);
            CloseHandle(ov.hEvent);
            return false;
        }
        ok = GetOverlappedResult(handle_, &ov, &written, FALSE);
    }
    CloseHandle(ov.hEvent);
    return ok && written == len;
}

int HidDevice::read_report(uint8_t* out, size_t len, DWORD timeout_ms) {
    if (!is_open()) return -1;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return -1;

    DWORD read = 0;
    BOOL ok = ReadFile(handle_, out, static_cast<DWORD>(len), &read, &ov);
    if (!ok) {
        DWORD err = GetLastError();
        if (err != ERROR_IO_PENDING) {
            CloseHandle(ov.hEvent);
            return -1;
        }
        DWORD wait = WaitForSingleObject(ov.hEvent, timeout_ms);
        if (wait == WAIT_TIMEOUT) {
            CancelIoEx(handle_, &ov);
            GetOverlappedResult(handle_, &ov, &read, TRUE);
            CloseHandle(ov.hEvent);
            return 0;
        }
        if (wait != WAIT_OBJECT_0) {
            CancelIoEx(handle_, &ov);
            GetOverlappedResult(handle_, &ov, &read, TRUE);
            CloseHandle(ov.hEvent);
            return -1;
        }
        ok = GetOverlappedResult(handle_, &ov, &read, FALSE);
    }
    CloseHandle(ov.hEvent);
    return ok ? static_cast<int>(read) : -1;
}

static bool path_contains_mi01(const std::wstring& path) {
    std::wstring lower = path;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return lower.find(L"&mi_01") != std::wstring::npos;
}

std::vector<HidTarget> HidDevice::enumerate_m410() {
    std::vector<HidTarget> results;
    GUID hid_guid{};
    HidD_GetHidGuid(&hid_guid);

    HDEVINFO info_set = SetupDiGetClassDevsW(
        &hid_guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (info_set == INVALID_HANDLE_VALUE) return results;

    SP_DEVICE_INTERFACE_DATA if_data{};
    if_data.cbSize = sizeof(if_data);

    for (DWORD i = 0; SetupDiEnumDeviceInterfaces(info_set, nullptr, &hid_guid, i, &if_data); ++i) {
        DWORD req = 0;
        SetupDiGetDeviceInterfaceDetailW(info_set, &if_data, nullptr, 0, &req, nullptr);
        if (req == 0) continue;

        std::vector<uint8_t> buf(req);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(info_set, &if_data, detail, req, nullptr, nullptr))
            continue;

        std::wstring path = detail->DevicePath;
        if (!path_contains_mi01(path)) continue;

        // Open metadata-only handle first to read VID/PID and HID caps safely.
        HANDLE h = CreateFileW(
            path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) continue;

        HIDD_ATTRIBUTES attrs{};
        attrs.Size = sizeof(attrs);
        bool match = false;
        uint16_t vid = 0, pid = 0;
        if (HidD_GetAttributes(h, &attrs)) {
            vid = attrs.VendorID;
            pid = attrs.ProductID;
            if (vid == kLenovoVid && (pid == kCablePid || pid == kReceiverPid)) {
                PHIDP_PREPARSED_DATA preparsed = nullptr;
                if (HidD_GetPreparsedData(h, &preparsed) && preparsed) {
                    HIDP_CAPS caps{};
                    if (HidP_GetCaps(preparsed, &caps) == HIDP_STATUS_SUCCESS) {
                        if (caps.UsagePage == kUsagePage && caps.Usage == kUsage &&
                            caps.InputReportByteLength == 64 &&
                            caps.OutputReportByteLength == 64) {
                            match = true;
                        }
                    }
                    HidD_FreePreparsedData(preparsed);
                }
            }
        }
        CloseHandle(h);

        if (match) {
            HidTarget t;
            t.path = path;
            t.vid = vid;
            t.pid = pid;
            t.is_cable = (pid == kCablePid);
            results.push_back(std::move(t));
        }
    }

    SetupDiDestroyDeviceInfoList(info_set);

    // Always try USB cable before 2.4 GHz receiver.
    std::stable_sort(results.begin(), results.end(),
                     [](const HidTarget& a, const HidTarget& b) {
                         return a.is_cable && !b.is_cable;
                     });
    return results;
}

} // namespace m410
