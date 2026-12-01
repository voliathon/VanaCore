#include "decorations.hpp"

#include <cstring>

namespace vanacore::decorations {
namespace {

constexpr std::size_t kHeader = 0x1C; // the buffer's header

// 0x00E: the entity's id (0x04, its zone in bits 12 to 23), what the update holds (0x0A: 0x01 the position, 0x20 the entity
// gone), its height (0x10: up is smaller), the GroundFlag (0x18's bit 15), the kind of look (0x30: 0 a model of its own),
// the model (0x32) and the name (0x34; the decorations' is five spaces).
constexpr std::uint16_t kEntity = 0x00E;
constexpr std::size_t kId = 0x04, kSent = 0x0A, kHeight = 0x10, kFlags = 0x18, kLook = 0x30, kModel = 0x32, kName = 0x34;
constexpr std::uint8_t kPosition = 0x01, kGone = 0x20;
constexpr std::uint16_t kGroundFlag = 0x8000;
constexpr char kBlank[] = "     ";

// The decorations' models, and how much lower than they are the server sends Bastok's
constexpr std::uint16_t kFirstModel = 0x4D9, kLastModel = 0x4E0;
constexpr float kLowered = 1.75f;

template <typename T>
T at(const std::uint8_t* packet, std::size_t offset)
{
    T value;
    std::memcpy(&value, packet + offset, sizeof(value));
    return value;
}

// Bastok Mines, Bastok Markets, Port Bastok
bool bastok(unsigned zone)
{
    return zone >= 234 && zone <= 236;
}

// Southern and Northern San d'Oria, Bastok's, Windurst Waters and Walls, Port Windurst, Windurst Woods
bool decorated(unsigned zone)
{
    return zone == 230 || zone == 231 || bastok(zone) || (zone >= 238 && zone <= 241);
}

void on_entity(std::uint8_t* packet, std::size_t length)
{
    if (length < kName + sizeof(kBlank) || (packet[kSent] & kPosition) == 0 || (packet[kSent] & kGone) != 0)
        return;
    const unsigned zone = (at<std::uint32_t>(packet, kId) >> 12) & 0xFFF;
    const auto model = at<std::uint16_t>(packet, kModel);
    const auto flags = at<std::uint16_t>(packet, kFlags);
    if (!decorated(zone) || (flags & kGroundFlag) != 0 || at<std::uint16_t>(packet, kLook) != 0 || model < kFirstModel ||
        model > kLastModel || std::memcmp(packet + kName, kBlank, sizeof(kBlank)) != 0)
        return;
    const auto kept = static_cast<std::uint16_t>(flags | kGroundFlag);
    std::memcpy(packet + kFlags, &kept, sizeof(kept));
    if (bastok(zone)) {
        const float height = at<float>(packet, kHeight) - kLowered;
        std::memcpy(packet + kHeight, &height, sizeof(height));
    }
}

} // namespace

void on_received(std::uint8_t* buffer, std::size_t size)
{
    if (buffer == nullptr)
        return;
    for (std::size_t offset = kHeader; offset + 4 <= size;) {
        const auto head = at<std::uint16_t>(buffer, offset);
        const std::size_t length = static_cast<std::size_t>(head >> 9) * 4;
        if (length < 4 || offset + length > size)
            break;
        if ((head & 0x1FF) == kEntity)
            on_entity(buffer + offset, length);
        offset += length;
    }
}

} // namespace vanacore::decorations
