#pragma once

#include <windows.h>

#include <cstdio>
#include <string>

#include <vanacore/console.hpp>
#include <vanacore/log_file.hpp>

// VanaCore.exe's lines: on its console in xiloader's style, and in logs\vanacore.log
namespace vanacore::out {

inline constexpr WORD kMagenta = kConsoleMagenta;
inline constexpr WORD kRed = kConsoleRed;
inline constexpr WORD kGrey = kConsoleGrey;
inline constexpr WORD kYellow = kConsoleYellow;
inline constexpr WORD kGreen = FOREGROUND_GREEN | FOREGROUND_INTENSITY;

// logs\vanacore.log, shared with VanaCore.Core in the game
LogFile& log();

// A line in vanacore.log only, marked as VanaCore.exe's.
void note(const std::wstring& message);

// One line in xiloader's style on the console only: the bootloader shares this console, so VanaCore's lines sit in with
// its output. For what mustn't be in a log (a recovery code, a one-time password's secret) too.
void show(const FILE* stream, const std::wstring& message, WORD color);

// The same, and logged too.
void say(const FILE* stream, const std::wstring& message, WORD color);

} // namespace vanacore::out
