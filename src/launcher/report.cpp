#include "report.hpp"

namespace vanacore::out {

LogFile& log()
{
    static LogFile file;
    return file;
}

void note(const std::wstring& message)
{
    log().write(L"[VanaCore.exe] " + message);
}

void show(const FILE* stream, const std::wstring& message, WORD color)
{
    write_console_line(GetStdHandle(stream == stderr ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE), message, color);
}

void say(const FILE* stream, const std::wstring& message, WORD color)
{
    show(stream, message, color);
    note(message);
}

} // namespace vanacore::out
