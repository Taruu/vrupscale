#pragma once
#include <windows.h>
#include <stdio.h>
#include <string>

// Writer thread only. Keep the active file and four older generations.
inline void RotateLog(FILE *&f, const std::wstring &path, size_t incoming)
{
    if (!f) {
        f = _wfopen(path.c_str(), L"ab");
        if (f) _fseeki64(f, 0, SEEK_END);
    }
    if (!f) return;
    if (_ftelli64(f) + (long long)incoming <= 16ll*1024*1024) return;
    fclose(f);
    for (int i = 4; i > 0; --i) {
        auto src = i == 1 ? path : path + L"." + std::to_wstring(i-1);
        auto dst = path + L"." + std::to_wstring(i);
        MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    f = _wfopen(path.c_str(), L"ab");
    if (f) _fseeki64(f, 0, SEEK_END);
}
