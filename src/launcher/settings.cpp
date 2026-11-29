#include "settings.hpp"

#include <filesystem>

#include "ini.hpp"

namespace vanacore {

Settings load_settings(const std::wstring& vanacore_dir, const std::wstring& ini)
{
    namespace fs = std::filesystem;
    const fs::path dir(vanacore_dir);

    Settings settings;
    // An absolute path replaces dir; lexically_normal() also collapses ".\\pol.exe"-style doubled backslashes.
    // None: VanaCore logs in itself.
    const std::wstring bootloader = ini_read(ini, L"client", L"bootloader");
    if (!bootloader.empty())
        settings.bootloader = (dir / bootloader).lexically_normal().wstring();
    settings.attached = GetPrivateProfileIntW(L"client", L"attached", 0, ini.c_str()) != 0;
    settings.autoclose = GetPrivateProfileIntW(L"client", L"autoclose", 0, ini.c_str()) != 0;
    settings.retail = GetPrivateProfileIntW(L"client", L"retail", 0, ini.c_str()) != 0;
    settings.retail_region = ini_read(ini, L"client", L"retail.region");
    // Unset is FFXI's quick start button; set, even to nothing, is what it says
    settings.retail_args = ini_read(ini, L"client", L"retail.args", kDefaultRetailArgs);
    // Not pol=: that is the CatsEyeXI client's PlayOnline, which a vanacore.ini made for it keeps whether or not retail=1
    const std::wstring retail_pol = ini_read(ini, L"client", L"retail.pol");
    if (!retail_pol.empty())
        settings.retail_pol = (dir / retail_pol).lexically_normal().wstring();
    // as VanaCore.Core takes them (game_files.cpp): from VanaCore's folder unless absolute, no trailing backslash
    const auto folder = [&](const wchar_t* key) {
        const std::wstring value = ini_read(ini, L"client", key);
        if (value.empty())
            return std::wstring();
        std::wstring path = (dir / value).lexically_normal().wstring();
        while (path.size() > 3 && path.back() == L'\\')
            path.pop_back();
        return path;
    };
    settings.pol = folder(L"pol");
    settings.ffxi = folder(L"ffxi");
    settings.server = ini_read(ini, L"server", L"server", kDefaultServer);
    // GetPrivateProfileString drops enclosing quotes: password="a b" reads as a b.
    settings.user = ini_read(ini, L"server", L"user");
    settings.password = ini_read(ini, L"server", L"password");
    settings.login_version = ini_read(ini, L"server", L"loginversion");
    const auto port = [&](const wchar_t* key) {
        const UINT value = GetPrivateProfileIntW(L"server", key, 0, ini.c_str());
        return static_cast<std::uint16_t>(value <= 65535 ? value : 0);
    };
    settings.auth_port = port(L"authport");
    settings.data_port = port(L"dataport");
    settings.view_port = port(L"viewport");
    settings.profile_port = port(L"profileport");
    settings.fingerprint = ini_read(ini, L"server", L"fingerprint");
    settings.hairpin = GetPrivateProfileIntW(L"server", L"hairpin", 0, ini.c_str()) != 0;
    return settings;
}

} // namespace vanacore
