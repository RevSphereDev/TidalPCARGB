#pragma once
#include "hal/GigabyteBios.h"

#include <format>
#include <optional>
#include <string>
#include <vector>

// Writes down what it is asked, and always gives the same answer.
class RecordingBios final : public tidal::BiosFunctions {
public:
    RecordingBios(std::vector<std::string>& calls, std::optional<uint32_t> answer) : calls_(calls), answer_(answer) {}

    std::optional<uint32_t> Call(uint32_t function, std::span<const uint8_t> input) override
    {
        std::string call = std::format("{}:", function);
        for (const uint8_t byte : input) call += std::format(" {:02X}", byte);
        calls_.push_back(std::move(call));
        return answer_;
    }

private:
    std::vector<std::string>& calls_;
    std::optional<uint32_t> answer_;
};

// A lock that only this test knows.
inline tidal::UniqueHandle NewMutex()
{
    return tidal::UniqueHandle(::CreateMutexW(nullptr, FALSE, nullptr));
}
