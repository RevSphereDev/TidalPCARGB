#pragma once
// What the service and the sandboxed program tell each other, through a piece of shared memory.
#include "scripts/LuaScript.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace tidal {

// The shared memory: the size of a message (4 bytes) and then the message.
inline constexpr size_t kSharedSize = 1024 * 1024;
inline constexpr size_t kMaxMessage = kSharedSize - sizeof(uint32_t);

struct LoadScript {
    uint32_t script = 0;
    std::string text;
};
struct ForgetScript {
    uint32_t script = 0;
};
struct DrawScript {
    uint32_t script = 0;
    std::string zone; // Every zone has its own copy of the script, with its own variables.
    ScriptPicture picture;
};
using ScriptRequest = std::variant<LoadScript, ForgetScript, DrawScript>;

std::vector<std::byte> ToBytes(const ScriptRequest& request);
std::vector<std::byte> ToBytes(const ScriptAnswer& answer);

// Empty when the bytes are not exactly one message.
std::optional<ScriptRequest> ParseRequest(std::span<const std::byte> bytes);

// The answer comes from a program that runs code from strangers, so nothing in it is trusted. Empty unless it is
// well-formed, and has `leds` colors when it is Ok.
std::optional<ScriptAnswer> ParseAnswer(std::span<const std::byte> bytes, size_t leds);

} // namespace tidal
