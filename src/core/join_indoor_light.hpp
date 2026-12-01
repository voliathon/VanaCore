#pragma once

// [graphics.effects] indoor_bright (0 to 5) and indoor_dark (0 to 1) made one setting, indoor_light (-1 to 1), once (registry.cpp
// reset_old_defaults' step 5). Their .enabled switches are taken out with them: one switched off counts as 0.

#include "log.hpp"

#include <windows.h>

#include <cwchar>
#include <string>

namespace vanacore {

inline void join_indoor_light(const wchar_t* ini)
{
    constexpr const wchar_t* kSection = L"graphics.effects";
    const auto take = [ini](const wchar_t* key) {
        wchar_t value[64] = {};
        GetPrivateProfileStringW(kSection, key, L"", value, 64, ini);
        const std::wstring enabled = std::wstring(key) + L".enabled";
        const bool on = GetPrivateProfileIntW(kSection, enabled.c_str(), 1, ini) != 0;
        WritePrivateProfileStringW(kSection, key, nullptr, ini);
        WritePrivateProfileStringW(kSection, enabled.c_str(), nullptr, ini);
        const double number = std::wcstod(value, nullptr);
        return on && number > 0 ? number : 0.0;
    };
    double light = take(L"indoor_bright") / 5.0 - take(L"indoor_dark");
    light = light > 1.0 ? 1.0 : light < -1.0 ? -1.0 : light;
    wchar_t has[64] = {};
    GetPrivateProfileStringW(kSection, L"elight_lamp", L"", has, 64, ini);
    if (light != 0.0 || std::wcstod(has, nullptr) > 0) // used already: the switch over them, new with this, is on
        WritePrivateProfileStringW(kSection, L"indoor_lighting", L"1", ini);
    GetPrivateProfileStringW(kSection, L"indoor_light", L"", has, 64, ini);
    if (light == 0.0 || has[0] != L'\0')
        return;
    wchar_t text[32] = {};
    swprintf_s(text, L"%.2f", light);
    WritePrivateProfileStringW(kSection, L"indoor_light", text, ini);
    log::write(L"Settings: [graphics.effects] indoor_bright and indoor_dark are one now: indoor_light=%ls", text);
}

} // namespace vanacore
