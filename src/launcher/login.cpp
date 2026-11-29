#include "login.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <regex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <vanacore/tls.hpp>

#include "text.hpp"

namespace vanacore::login {
namespace {

using text::utf8;
using text::wide;

// --- JSON: just what the login's request and reply need ------------------------------------------

std::string json_string(const std::string& text)
{
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char escaped[8];
                sprintf_s(escaped, "\\u%04x", static_cast<unsigned char>(c));
                out += escaped;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

struct Value {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    double number = 0;
    std::string text;
    std::vector<Value> items;
    std::vector<std::pair<std::string, Value>> members;

    const Value* member(std::string_view name) const
    {
        for (const auto& [key, value] : members)
            if (key == name)
                return &value;
        return nullptr;
    }
};

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    bool parse(Value& out)
    {
        if (!value(out, 0))
            return false;
        space();
        return at_ == text_.size();
    }

private:
    void space()
    {
        while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\n' || text_[at_] == '\r'))
            ++at_;
    }

    bool literal(std::string_view word)
    {
        if (text_.substr(at_, word.size()) != word)
            return false;
        at_ += word.size();
        return true;
    }

    static void append_utf8(std::string& out, unsigned long code)
    {
        if (code < 0x80) {
            out += static_cast<char>(code);
        } else if (code < 0x800) {
            out += static_cast<char>(0xC0 | (code >> 6));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else if (code < 0x10000) {
            out += static_cast<char>(0xE0 | (code >> 12));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (code >> 18));
            out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (code & 0x3F));
        }
    }

    bool hex4(unsigned long& code)
    {
        if (at_ + 4 > text_.size())
            return false;
        code = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = text_[at_++];
            code <<= 4;
            if (c >= '0' && c <= '9')
                code |= static_cast<unsigned long>(c - '0');
            else if (c >= 'a' && c <= 'f')
                code |= static_cast<unsigned long>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F')
                code |= static_cast<unsigned long>(c - 'A' + 10);
            else
                return false;
        }
        return true;
    }

    bool string(std::string& out)
    {
        if (at_ >= text_.size() || text_[at_] != '"')
            return false;
        ++at_;
        while (at_ < text_.size()) {
            const char c = text_[at_++];
            if (c == '"')
                return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (at_ >= text_.size())
                return false;
            const char escaped = text_[at_++];
            switch (escaped) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned long code = 0;
                if (!hex4(code))
                    return false;
                // a surrogate pair's second half
                if (code >= 0xD800 && code <= 0xDBFF && literal("\\u")) {
                    unsigned long low = 0;
                    if (!hex4(low))
                        return false;
                    code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                }
                append_utf8(out, code);
                break;
            }
            default:
                return false;
            }
        }
        return false;
    }

    bool value(Value& out, int depth)
    {
        if (depth > 32)
            return false;
        space();
        if (at_ >= text_.size())
            return false;
        const char c = text_[at_];
        if (c == '{') {
            ++at_;
            out.type = Value::Type::Object;
            space();
            if (at_ < text_.size() && text_[at_] == '}') {
                ++at_;
                return true;
            }
            for (;;) {
                space();
                std::string key;
                if (!string(key))
                    return false;
                space();
                if (at_ >= text_.size() || text_[at_++] != ':')
                    return false;
                Value member;
                if (!value(member, depth + 1))
                    return false;
                out.members.emplace_back(std::move(key), std::move(member));
                space();
                if (at_ >= text_.size())
                    return false;
                if (text_[at_] == ',') {
                    ++at_;
                    continue;
                }
                if (text_[at_++] != '}')
                    return false;
                return true;
            }
        }
        if (c == '[') {
            ++at_;
            out.type = Value::Type::Array;
            space();
            if (at_ < text_.size() && text_[at_] == ']') {
                ++at_;
                return true;
            }
            for (;;) {
                Value item;
                if (!value(item, depth + 1))
                    return false;
                out.items.push_back(std::move(item));
                space();
                if (at_ >= text_.size())
                    return false;
                if (text_[at_] == ',') {
                    ++at_;
                    continue;
                }
                if (text_[at_++] != ']')
                    return false;
                return true;
            }
        }
        if (c == '"') {
            out.type = Value::Type::String;
            return string(out.text);
        }
        if (literal("true")) {
            out.type = Value::Type::Bool;
            out.number = 1;
            return true;
        }
        if (literal("false")) {
            out.type = Value::Type::Bool;
            return true;
        }
        if (literal("null")) {
            out.type = Value::Type::Null;
            return true;
        }
        // a number
        const size_t start = at_;
        while (at_ < text_.size() && std::strchr("+-0123456789.eE", text_[at_]) != nullptr)
            ++at_;
        if (at_ == start)
            return false;
        out.type = Value::Type::Number;
        out.number = std::strtod(std::string(text_.substr(start, at_ - start)).c_str(), nullptr);
        return true;
    }

    std::string_view text_;
    size_t at_ = 0;
};

// True once `text` holds a whole JSON object: its braces close, outside strings.
bool whole_object(std::string_view text)
{
    int depth = 0;
    bool in_string = false, escaped = false, opened = false;
    for (const char c : text) {
        if (in_string) {
            if (escaped)
                escaped = false;
            else if (c == '\\')
                escaped = true;
            else if (c == '"')
                in_string = false;
            continue;
        }
        if (c == '"')
            in_string = true;
        else if (c == '{')
            ++depth, opened = true;
        else if (c == '}' && --depth == 0 && opened)
            return true;
    }
    return false;
}

struct Winsock {
    bool ready = false;
    Winsock()
    {
        WSADATA data{};
        ready = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~Winsock()
    {
        if (ready)
            WSACleanup();
    }
};

} // namespace

bool resolve(const std::wstring& server, std::uint32_t& address, std::wstring& message)
{
    Winsock winsock;
    if (!winsock.ready) {
        message = L"Windows' networking (winsock) wouldn't start.";
        return false;
    }
    addrinfoW hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfoW* found = nullptr;
    const int error = GetAddrInfoW(server.c_str(), nullptr, &hints, &found);
    if (error != 0 || found == nullptr) {
        message = L"Couldn't find the server " + server + L" (winsock error " + std::to_wstring(error) +
                  L"). Check your internet connection.";
        return false;
    }
    address = reinterpret_cast<const sockaddr_in*>(found->ai_addr)->sin_addr.s_addr;
    FreeAddrInfoW(found);
    return true;
}

bool parse_version(const std::wstring& text, Version& version)
{
    Version parsed = {0, 0, 0};
    size_t part = 0, at = 0;
    for (;;) {
        const size_t dot = text.find(L'.', at);
        const std::wstring number = text.substr(at, dot == std::wstring::npos ? std::wstring::npos : dot - at);
        if (part == parsed.size() || number.empty() || number.size() > 3 ||
            number.find_first_not_of(L"0123456789") != std::wstring::npos)
            return false;
        parsed[part] = std::stoi(number);
        if (parsed[part++] > 255)
            return false;
        if (dot == std::wstring::npos)
            break;
        at = dot + 1;
    }
    if (part < 2)
        return false;
    version = parsed;
    return true;
}

namespace {

// The version a server's refusal asks for: "This server requires version 3.0.x." (LandSandBoat from 2026-09-26), "Please
// update to version '2.1.x'." (before). False if the message names none.
bool required_version(const std::wstring& message, Version& version)
{
    std::wsmatch found;
    if (!std::regex_search(message, found, std::wregex(L"version '?(\\d{1,3})\\.(\\d{1,3})\\.x")))
        return false;
    version = {std::stoi(found[1].str()), std::stoi(found[2].str()), 0};
    return version[0] <= 255 && version[1] <= 255;
}

// The request as the server reads it. The trust fields go with a login only, as xiloader sends them, and the token only
// to a server presenting the key it was given by.
std::string request_json(const Request& request, const Version& version, const std::string& key)
{
    std::string json = "{\"command\":" + std::to_string(static_cast<int>(request.command)) +
                       ",\"username\":" + json_string(utf8(request.user)) +
                       ",\"password\":" + json_string(utf8(request.password)) + ",\"otp\":" + json_string(utf8(request.otp)) +
                       ",\"new_password\":" + json_string(utf8(request.new_password));
    if (request.command == Command::LogIn) {
        const bool token = !request.trust_token.empty() && request.trust_key == key;
        json += ",\"trust_token\":" + json_string(token ? request.trust_token : std::string()) +
                ",\"trust_this_computer\":" + (request.trust_this_computer ? "true" : "false");
    }
    return json + ",\"version\":[" + std::to_string(version[0]) + "," + std::to_string(version[1]) + "," +
           std::to_string(version[2]) + "]}";
}

// A string member's text, or null
const std::string* text_of(const Value& json, std::string_view name)
{
    const Value* member = json.member(name);
    return member != nullptr && member->type == Value::Type::String ? &member->text : nullptr;
}

// LogIn's success: the account and session, and a trust token if the server gave one
void logged_in(const Value& json, Result& result)
{
    const Value* id = json.member("account_id");
    const Value* hash = json.member("session_hash");
    if (id == nullptr || id->type != Value::Type::Number || hash == nullptr || hash->type != Value::Type::Array ||
        hash->items.size() != sizeof(result.session_hash)) {
        result.message = L"The login server accepted the login but sent no account or session.";
        return;
    }
    result.account_id = static_cast<std::uint32_t>(id->number);
    for (size_t i = 0; i < hash->items.size(); ++i)
        result.session_hash[i] = static_cast<std::uint8_t>(static_cast<int>(hash->items[i].number) & 0xFF);
    if (const std::string* token = text_of(json, "trust_token"))
        result.trust_token = *token;
    if (const Value* expires = json.member("trust_expires"); expires != nullptr && expires->type == Value::Type::Number)
        result.trust_expires = static_cast<long long>(expires->number);
    result.outcome = Outcome::LoggedIn;
}

// What a result code with nothing else in the reply comes to, for the player
Outcome outcome_of(Code code, const Request& request, const Version& version, std::wstring& message)
{
    switch (code) {
    case Code::Wrong:
        message = request.otp.empty() ? L"Wrong username or password."
                                      : L"Wrong username, password or one-time password.";
        return Outcome::Refused;
    case Code::Fail:
        message = L"This account can't log in (it doesn't exist, or it's suspended).";
        return Outcome::Refused;
    case Code::AlreadyLoggedIn:
        message = L"This account is already logged in.";
        return Outcome::Refused;
    case Code::VersionUnsupported:
        message = L"The server doesn't support this VanaCore's login (xiloader " + std::to_wstring(version[0]) + L"." +
                  std::to_wstring(version[1]) + L"). Update VanaCore.";
        return Outcome::Refused;
    case Code::TrustRefused:
        message = L"The server no longer trusts this computer for the account (the trust ran out, or was taken "
                  L"back): the one-time password is needed.";
        return Outcome::Refused;
    case Code::Created:
        message = L"Account created.";
        return Outcome::Done;
    case Code::Taken:
        message = L"That username is taken.";
        return Outcome::Refused;
    case Code::CreationOff:
        message = L"This server doesn't make accounts this way.";
        return Outcome::Refused;
    case Code::NotCreated:
        message = L"The server couldn't make the account.";
        return Outcome::Refused;
    case Code::PasswordChanged:
        message = L"Password changed.";
        return Outcome::Done;
    case Code::PasswordNotChanged:
        message = L"The password wasn't changed (wrong username, password or one-time password).";
        return Outcome::Refused;
    case Code::TotpRemoved:
        message = L"The one-time password is off for this account: logging in needs only the password now.";
        return Outcome::Done;
    default:
        message = L"The login server refused the request (code " + std::to_wstring(static_cast<int>(code)) + L").";
        return Outcome::Refused;
    }
}

// The reply's meaning, into `result`
void read_reply(const Value& json, const Request& request, const Version& version, Result& result)
{
    const Value* code = json.member("result");
    if (code == nullptr || code->type != Value::Type::Number) {
        result.message = L"The login server's reply had no result.";
        return;
    }
    result.code = static_cast<Code>(static_cast<int>(code->number));
    if (result.code == Code::LoggedIn) {
        logged_in(json, result);
    } else if (result.code == Code::TotpCreated) {
        const std::string* uri = text_of(json, "TOTP_uri");
        result.totp_uri = uri != nullptr ? wide(*uri) : L"";
        result.outcome = result.totp_uri.empty() ? Outcome::ServerProblem : Outcome::Done;
        if (result.totp_uri.empty())
            result.message = L"The login server made a one-time password but didn't send its secret.";
    } else if (result.code == Code::TotpVerified) {
        const std::string* recovery = text_of(json, "recovery_code");
        result.recovery_code = recovery != nullptr ? wide(*recovery) : L"";
        result.outcome = Outcome::Done;
    } else {
        result.outcome = outcome_of(result.code, request, version, result.message);
    }
}

// The reply read, parsed and understood, into `result`. `required` as attempt()'s.
void take_reply(tls::Client& tls, const std::wstring& where, const Request& request, const Version& version,
                Result& result, Version& required)
{
    std::wstring error;
    std::string reply;
    if (!tls.read(reply, [](const std::string& text) { return whole_object(text); }, error)) {
        result.no_reply = reply.empty();
        result.message = reply.empty() ? L"The login server at " + where + L" didn't reply" +
                                             (error.empty() ? L"" : L" (" + error + L")") + L"."
                                       : L"The login server's reply made no sense.";
        return;
    }
    Value json;
    const bool parsed = Parser(reply).parse(json) && json.type == Value::Type::Object;
    SecureZeroMemory(reply.data(), reply.size()); // a trust token, a recovery code
    if (!parsed) {
        result.message = L"The login server's reply made no sense.";
        return;
    }
    // A message of the server's own (an unsupported version, maintenance, ...)
    if (const std::string* message = text_of(json, "error_message"); message != nullptr && !message->empty()) {
        result.outcome = Outcome::Refused;
        result.message = wide(*message);
        required_version(result.message, required);
        return;
    }
    read_reply(json, request, version, result);
}

// One request, reporting `version`: a refusal for the version says the one the server wants in `required` (else it's
// left as it is)
Result attempt(const Server& server, const Request& request, const Version& version, const KeyCheck& check,
               Version& required)
{
    Result result;
    result.version = version;
    const std::wstring where = server.host + L":" + std::to_wstring(server.port);
    std::wstring error;
    const std::unique_ptr<tls::Client> tls = tls::connect(server.address, server.port, server.host, server.timeout_ms, error);
    if (tls == nullptr) {
        result.message = L"Couldn't reach the login server at " + where + L": " + error + L".";
        return result;
    }
    // Before anything is sent: the server is held to the key on record
    result.server_key = tls->server_key();
    if (result.server_key.empty()) {
        result.message = L"The login server at " + where + L" presented no certificate (or its key couldn't be read).";
        return result;
    }
    if (check && !check(result.server_key, result.message)) {
        result.outcome = Outcome::Untrusted;
        return result;
    }
    std::string text = request_json(request, version, result.server_key);
    const bool sent = tls->write(text);
    SecureZeroMemory(text.data(), text.size());
    if (!sent) {
        result.message = L"Couldn't send the request to " + where + L".";
        return result;
    }
    take_reply(*tls, where, request, version, result, required);
    return result;
}

// --json's values, from the parser's
Field field_of(const Value& value)
{
    Field field;
    switch (value.type) {
    case Value::Type::String:
        field.kind = Field::Kind::String;
        field.text = wide(value.text);
        break;
    case Value::Type::Number:
        field.kind = Field::Kind::Number;
        field.number = value.number;
        break;
    case Value::Type::Bool:
        field.kind = Field::Kind::Bool;
        field.number = value.number;
        break;
    default:
        break;
    }
    return field;
}
} // namespace

bool speaks(const Version& version)
{
    return version[0] == 2 || version[0] == 3;
}

void Request::wipe()
{
    for (std::wstring* text : {&password, &otp, &new_password})
        SecureZeroMemory(text->data(), text->size() * sizeof(wchar_t));
    SecureZeroMemory(trust_token.data(), trust_token.size());
}

void Result::wipe()
{
    SecureZeroMemory(trust_token.data(), trust_token.size());
    SecureZeroMemory(recovery_code.data(), recovery_code.size() * sizeof(wchar_t));
    SecureZeroMemory(totp_uri.data(), totp_uri.size() * sizeof(wchar_t));
}

Result send(const Server& server, const Request& request, const Version& version, bool negotiate, const KeyCheck& check)
{
    Winsock winsock;
    if (!winsock.ready) {
        Result result;
        result.message = L"Windows' networking (winsock) wouldn't start.";
        return result;
    }
    Version required = version;
    Result result = attempt(server, request, version, check, required);
    // A server that wants another version VanaCore speaks is asked again, once, with it: the version is checked before
    // anything else, so the refusal isn't a failed login
    if (negotiate && result.outcome == Outcome::Refused && speaks(required) &&
        (required[0] != version[0] || required[1] != version[1]))
        result = attempt(server, request, required, check, required);
    return result;
}

bool parse_object(const std::string& text, std::vector<std::pair<std::string, Field>>& members)
{
    Value json;
    if (!Parser(text).parse(json) || json.type != Value::Type::Object)
        return false;
    members.clear();
    for (const auto& [name, value] : json.members)
        members.emplace_back(name, field_of(value));
    return true;
}

} // namespace vanacore::login
