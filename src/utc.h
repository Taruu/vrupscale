#pragma once
#include <windows.h>
#include <cstdio>

namespace vu {
// Use the same UTC instant for a session's filename and its saved time.
struct UtcStamp {
    SYSTEMTIME time{};
    char iso[32]{};
    UtcStamp() {
        GetSystemTime(&time);
        std::snprintf(iso, sizeof(iso), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
                      time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute,
                      time.wSecond, time.wMilliseconds);
    }
};
}
