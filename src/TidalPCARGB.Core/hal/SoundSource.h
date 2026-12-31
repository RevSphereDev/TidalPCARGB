#pragma once
#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace tidal {

// Hands out what the PC plays. All calls come from one thread.
class SoundSource {
public:
    static constexpr int kSampleRate = 48000;

    virtual ~SoundSource() = default;

    // Can be tried again when it fails.
    virtual bool Open(std::string& error) = 0;
    virtual void Close() = 0;

    // Waits a few milliseconds and adds what was played since the last call: one channel with kSampleRate
    // samples per second, from -1 to 1. Adds nothing while nothing plays. Returns false when it must be opened
    // again, for example because the sound now goes to other speakers.
    virtual bool Read(std::vector<float>& samples) = 0;
};

// The sound of all programs, as Windows sends it to the default output. The volume that is set in Windows makes
// no difference. Works from a Windows service too. No microphone is used.
//
// While something listens, Windows keeps the PC awake. So it stops listening after `restAfter` of silence, and
// then only looks at the level meter of Windows until something plays again.
std::unique_ptr<SoundSource> CreatePlayedSound(std::chrono::seconds restAfter = std::chrono::seconds(30));

} // namespace tidal
