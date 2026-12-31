#include "common/Log.h"
#include "common/Win32.h"
#include "hal/SoundSource.h"

// These two must come first, or functiondiscoverykeys_devpkey.h does not work.
#include <initguid.h>
#include <mmdeviceapi.h>

#include <audioclient.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <ranges>

#pragma comment(lib, "ole32.lib")

namespace tidal {

namespace {

using Microsoft::WRL::ComPtr;
using namespace std::chrono_literals;

constexpr DWORD kLongestWaitMs = 20;
constexpr DWORD kRestMs = 50; // Between two looks at the level meter
constexpr auto kOutputCheckTime = 1s;
constexpr REFERENCE_TIME kBufferTime = 200 * 10'000; // 200 ms, in steps of 100 ns

std::string Explain(HRESULT result)
{
    if (result == HRESULT_FROM_WIN32(ERROR_NOT_FOUND)) return "Windows has no sound output right now";
    if (result == AUDCLNT_E_DEVICE_IN_USE) return "Another program uses the sound output alone";
    return Win32Message(static_cast<DWORD>(result));
}

class PlayedSound final : public SoundSource {
public:
    explicit PlayedSound(std::chrono::seconds restAfter) : restAfter_(restAfter) {}
    ~PlayedSound() override { Close(); }

    bool Open(std::string& error) override
    {
        Close();
        comStarted_ = SUCCEEDED(::CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        HRESULT result = OpenOutput();
        if (SUCCEEDED(result)) result = StartListening();
        if (FAILED(result)) {
            error = Explain(result);
            Close();
            return false;
        }
        if (outputId_ != loggedId_) LogInfo("Listening to what plays on {}", NameOf(output_.Get()));
        loggedId_ = outputId_;
        return true;
    }

    void Close() override
    {
        StopListening();
        meter_.Reset();
        volume_.Reset();
        output_.Reset();
        enumerator_.Reset();
        if (comStarted_) ::CoUninitialize();
        comStarted_ = false;
    }

    bool Read(std::vector<float>& samples) override
    {
        if (Clock::now() >= nextOutputCheck_) {
            nextOutputCheck_ = Clock::now() + kOutputCheckTime;
            ComPtr<IMMDevice> output;
            if (FAILED(FindOutput(output)) || IdOf(output.Get()) != outputId_) return false;
        }
        if (!client_) {
            ::Sleep(kRestMs);
            return MeterLevel() == 0 || SUCCEEDED(StartListening());
        }

        ::WaitForSingleObject(ready_.get(), kLongestWaitMs);
        const auto before = static_cast<std::ptrdiff_t>(samples.size());
        for (;;) {
            BYTE* data = nullptr;
            UINT32 count = 0;
            DWORD flags = 0;
            const HRESULT result = capture_->GetBuffer(&data, &count, &flags, nullptr, nullptr);
            if (result == AUDCLNT_S_BUFFER_EMPTY) break;
            if (FAILED(result)) return false; // The output is gone or was set up differently.
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) {
                samples.resize(samples.size() + count);
            } else {
                const auto* sound = reinterpret_cast<const float*>(data);
                samples.insert(samples.end(), sound, sound + count);
            }
            capture_->ReleaseBuffer(count);
        }
        const auto added = std::ranges::subrange(samples.begin() + before, samples.end());
        const auto factor = static_cast<float>(1 / VolumeFactor());
        for (float& sample : added) sample *= factor;

        RestInSilence(std::ranges::any_of(added, [](float sample) { return sample != 0; }));
        return true;
    }

private:
    using Clock = std::chrono::steady_clock;

    HRESULT FindOutput(ComPtr<IMMDevice>& output) const
    {
        return enumerator_->GetDefaultAudioEndpoint(eRender, eMultimedia, &output);
    }

    static std::wstring IdOf(IMMDevice* output)
    {
        LPWSTR id = nullptr;
        if (FAILED(output->GetId(&id))) return {};
        std::wstring result = id;
        ::CoTaskMemFree(id);
        return result;
    }

    static std::string NameOf(IMMDevice* output)
    {
        ComPtr<IPropertyStore> properties;
        PROPVARIANT name{};
        if (SUCCEEDED(output->OpenPropertyStore(STGM_READ, &properties))) properties->GetValue(PKEY_Device_FriendlyName, &name);
        const std::string result = name.vt == VT_LPWSTR ? Narrow(name.pwszVal) : "an output without a name";
        ::PropVariantClear(&name);
        return result;
    }

    HRESULT OpenOutput()
    {
        HRESULT result = ::CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&enumerator_));
        if (SUCCEEDED(result)) result = FindOutput(output_);
        if (FAILED(result)) return result;
        outputId_ = IdOf(output_.Get());
        nextOutputCheck_ = Clock::now() + kOutputCheckTime;
        meterWorks_ = false;

        // It also works without these two.
        output_->Activate(__uuidof(IAudioMeterInformation), CLSCTX_INPROC_SERVER, nullptr, &meter_);
        output_->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_INPROC_SERVER, nullptr, &volume_);
        // Speakers that set the volume themselves get the full sound, and so do we.
        DWORD hardware = 0;
        if (volume_ && SUCCEEDED(volume_->QueryHardwareSupport(&hardware)) && (hardware & ENDPOINT_HARDWARE_SUPPORT_VOLUME) != 0) {
            volume_.Reset();
        }
        return S_OK;
    }

    HRESULT StartListening()
    {
        constexpr DWORD kFlags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                 AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        const WAVEFORMATEX format{.wFormatTag = WAVE_FORMAT_IEEE_FLOAT,
                                  .nChannels = 1, // Windows mixes the others in.
                                  .nSamplesPerSec = kSampleRate,
                                  .nAvgBytesPerSec = kSampleRate * sizeof(float),
                                  .nBlockAlign = sizeof(float),
                                  .wBitsPerSample = 8 * sizeof(float)};
        HRESULT result = output_->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, &client_);
        if (SUCCEEDED(result)) result = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, kFlags, kBufferTime, 0, &format, nullptr);
        if (SUCCEEDED(result)) result = client_->SetEventHandle(ready_.get());
        if (SUCCEEDED(result)) result = client_->GetService(IID_PPV_ARGS(&capture_));
        if (SUCCEEDED(result)) result = client_->Start();
        lastHeard_ = Clock::now();
        return result;
    }

    void StopListening()
    {
        if (client_) client_->Stop();
        capture_.Reset();
        client_.Reset();
    }

    // Only once the meter has shown sound: not every output has one, and then it would never wake us.
    void RestInSilence(bool heard)
    {
        const auto now = Clock::now();
        if (heard) {
            lastHeard_ = now;
            meterWorks_ = meterWorks_ || MeterLevel() > 0;
        } else if (meterWorks_ && now - lastHeard_ > restAfter_) {
            StopListening();
        }
    }

    float MeterLevel() const
    {
        float level = 0;
        if (meter_) meter_->GetPeakValue(&level);
        return level;
    }

    // What the volume that is set in Windows does to the sound: 1 = nothing.
    double VolumeFactor() const
    {
        float decibels = 0;
        if (volume_ && FAILED(volume_->GetMasterVolumeLevel(&decibels))) return 1;
        return std::pow(10, std::clamp(decibels, -96.0f, 0.0f) / 20);
    }

    const std::chrono::seconds restAfter_;
    bool comStarted_ = false;
    ComPtr<IMMDeviceEnumerator> enumerator_;
    ComPtr<IMMDevice> output_;
    std::wstring outputId_;
    std::wstring loggedId_;
    Clock::time_point nextOutputCheck_;
    ComPtr<IAudioMeterInformation> meter_;
    ComPtr<IAudioEndpointVolume> volume_; // Null when the volume does not change what we get

    UniqueHandle ready_{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};
    ComPtr<IAudioClient> client_; // Null while resting
    ComPtr<IAudioCaptureClient> capture_;
    bool meterWorks_ = false;
    Clock::time_point lastHeard_;
};

} // namespace

std::unique_ptr<SoundSource> CreatePlayedSound(std::chrono::seconds restAfter)
{
    return std::make_unique<PlayedSound>(restAfter);
}

} // namespace tidal
