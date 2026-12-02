// A PlayOnline install's keys and its values that VanaCore's stand-in serves (kStandInKeys, StandInValue,
// kStandInValues). registry.cpp includes this inside its unnamed namespace, before the stand-in's code that reads them.
// It is no file of its own.
#pragma once

// The keys a PlayOnline install has under its root (PlayOnline, PlayOnlineUS or PlayOnlineEU), the
// vendor spelled SquareEnix (JP's is SQUARE). Only these are stood in for: any other key is the
// registry's own, so a look for one not there still finds nothing, as it would with PlayOnline installed.
constexpr std::wstring_view kStandInKeys[] = {
    L"",
    L"InstallFolder",
    L"Interface",
    L"Product",
    L"SquareEnix",
    L"SquareEnix\\FinalFantasyXI",
    L"SquareEnix\\PlayOnlineViewer",
    L"SquareEnix\\PlayOnlineViewer\\Settings",
    L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler",
    L"SquareEnix\\PlayOnlineViewer\\Settings\\Controller",
    L"SquareEnix\\PlayOnlineViewer\\SystemInfo",
    L"SquareEnix\\PlayOnlineViewer\\SystemInfo\\QCheck",
};

// A normal install's values (the CatsEyeXI launcher's reference ffxi.reg, with its resolutions and
// window mode), which a stand-in key serves for a value it doesn't hold: [ffxi.registry], [language]
// and the install folders come first, and a value the game writes to the stand-in is kept.
struct StandInValue {
    std::wstring_view key; // as kStandInKeys
    const char* name = nullptr;    // "" is the key's default value
    DWORD type = 0;
    DWORD number = 0;              // REG_DWORD
    const wchar_t* text = nullptr; // REG_SZ (environment variables expanded); REG_BINARY as hex
};
constexpr StandInValue kStandInValues[] = {
    {L"", "CommonFilesFolder", REG_SZ, 0, L"%CommonProgramFiles%\\"},
    {L"Interface", "", REG_SZ, 0, L""},
    {L"Interface", "0001", REG_SZ, 0, L"0"},
    {L"Interface", "1000", REG_SZ, 0, L"001b1394"},
    {L"Product", "0001", REG_BINARY, 0, L""},
    {L"SquareEnix\\FinalFantasyXI", "0000", REG_DWORD, 6, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0001", REG_DWORD, 1920, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0002", REG_DWORD, 1080, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0003", REG_DWORD, 2048, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0004", REG_DWORD, 2048, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0007", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0011", REG_DWORD, 2, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0017", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0018", REG_DWORD, 2, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0019", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0020", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0021", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0022", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0023", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0024", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0028", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0029", REG_DWORD, 20, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0030", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0031", REG_DWORD, 0x3BC49BA6, nullptr}, // the float 0.006
    {L"SquareEnix\\FinalFantasyXI", "0032", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0033", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0034", REG_DWORD, 3, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0035", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0036", REG_DWORD, 2, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0037", REG_DWORD, 1920, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0038", REG_DWORD, 1080, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0039", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0040", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0041", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0042", REG_SZ, 0, L"%USERPROFILE%\\Documents\\My Games\\FINAL FANTASY XI"},
    {L"SquareEnix\\FinalFantasyXI", "0043", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0044", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "0045", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\FinalFantasyXI", "bFirst", REG_BINARY, 0, L"00"},
    {L"SquareEnix\\FinalFantasyXI", "padguid000", REG_SZ, 0, L"{00000000-0000-0000-0000-000000000000}"},
    {L"SquareEnix\\FinalFantasyXI", "padmode000", REG_SZ, 0, L"1,0,0,0,1,1"},
    {L"SquareEnix\\FinalFantasyXI", "padsin000", REG_SZ, 0,
     L"8,9,13,12,10,0,1,3,2,15,-1,-1,14,-33,-33,32,32,-36,-36,35,35,6,7,5,4,11,-1,-1,-1,-1,-1,-1"},
    {L"SquareEnix\\PlayOnlineViewer", "FirstBootPlayMovie", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "FullScreen", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "Language", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "PlayAudio", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "PlayOpeningMovie", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "ResetSettings", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "SupportLanguage", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "UseGameController", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "WindowH", REG_DWORD, 480, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "WindowW", REG_DWORD, 640, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "WindowX", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings", "WindowY", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "AnchorDown", REG_DWORD, 0x34, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "AnchorLeft", REG_DWORD, 0x36, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "AnchorRight", REG_DWORD, 0x32, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "AnchorUp", REG_DWORD, 0x30, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "Cancel", REG_DWORD, 2, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "ChrCsrNext", REG_DWORD, 7, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "ChrCsrPrev", REG_DWORD, 6, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "ID", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "Menu", REG_DWORD, 0, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "Navi", REG_DWORD, 3, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "Ok", REG_DWORD, 1, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "PageNext", REG_DWORD, 5, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\Settings\\Controler", "PagePrev", REG_DWORD, 4, nullptr},
    {L"SquareEnix\\PlayOnlineViewer\\SystemInfo\\QCheck", "LastMeasurementTime", REG_BINARY, 0, L""},
};
