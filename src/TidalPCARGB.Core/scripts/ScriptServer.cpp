// The side of ScriptHost that runs in the sandbox.
#include "scripts/ScriptHost.h"

#include <cstring>
#include <map>
#include <tuple>

namespace tidal {

namespace {

constexpr std::chrono::minutes kUnusedTime{1};

class ScriptServer {
public:
    ScriptAnswer Answer(const ScriptRequest& request)
    {
        if (const auto* load = std::get_if<LoadScript>(&request)) {
            texts_[load->script] = load->text;
        } else if (const auto* forget = std::get_if<ForgetScript>(&request)) {
            texts_.erase(forget->script);
            std::erase_if(running_, [&](const auto& item) { return item.first.first == forget->script; });
        } else if (const auto* draw = std::get_if<DrawScript>(&request)) {
            return Draw(*draw);
        }
        return {};
    }

private:
    struct Running {
        explicit Running(const std::string& text) : script(text) {}
        LuaScript script;
        std::chrono::steady_clock::time_point used{};
    };

    ScriptAnswer Draw(const DrawScript& draw)
    {
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(running_, [&](const auto& item) { return now - item.second.used > kUnusedTime; });
        const std::pair key(draw.script, draw.zone);
        auto found = running_.find(key);
        if (found == running_.end()) {
            found = running_.emplace(std::piecewise_construct, std::forward_as_tuple(key),
                                     std::forward_as_tuple(texts_[draw.script])).first;
        }
        found->second.used = now;
        return found->second.script.Draw(draw.picture);
    }

    std::map<uint32_t, std::string> texts_;
    std::map<std::pair<uint32_t, std::string>, Running> running_;
};

} // namespace

void ServeScripts(HANDLE sharedMemory, HANDLE asked, HANDLE answered)
{
    auto* const shared = static_cast<std::byte*>(::MapViewOfFile(sharedMemory, FILE_MAP_ALL_ACCESS, 0, 0, kSharedSize));
    if (shared == nullptr) return;
    ScriptServer server;
    while (::WaitForSingleObject(asked, INFINITE) == WAIT_OBJECT_0) {
        uint32_t size = 0;
        std::memcpy(&size, shared, sizeof(size));
        const auto request = size <= kMaxMessage ? ParseRequest({shared + sizeof(size), size}) : std::nullopt;
        if (!request) return;
        const std::vector<std::byte> answer = ToBytes(server.Answer(*request));
        size = static_cast<uint32_t>(answer.size());
        std::memcpy(shared, &size, sizeof(size));
        std::memcpy(shared + sizeof(size), answer.data(), answer.size());
        ::SetEvent(answered);
    }
}

} // namespace tidal
