#include "scripts/ScriptMessages.h"

#include <cstring>
#include <type_traits>

namespace tidal {

namespace {

class Writer {
public:
    template <class T>
        requires std::is_arithmetic_v<T>
    void Add(T value)
    {
        const auto* bytes = reinterpret_cast<const std::byte*>(&value);
        bytes_.insert(bytes_.end(), bytes, bytes + sizeof(T));
    }
    void Add(const std::string& text)
    {
        Add(static_cast<uint32_t>(text.size()));
        const auto* bytes = reinterpret_cast<const std::byte*>(text.data());
        bytes_.insert(bytes_.end(), bytes, bytes + text.size());
    }
    void Add(const std::vector<Rgb>& colors)
    {
        Add(static_cast<uint32_t>(colors.size()));
        for (const Rgb color : colors) {
            for (const uint8_t channel : {color.r, color.g, color.b}) bytes_.push_back(std::byte{channel});
        }
    }
    std::vector<std::byte> Take() { return std::move(bytes_); }

private:
    std::vector<std::byte> bytes_;
};

// After the first mistake, everything reads as zero and Finished() is false.
class Reader {
public:
    explicit Reader(std::span<const std::byte> bytes) : rest_(bytes) {}

    template <class T>
        requires std::is_arithmetic_v<T>
    void Read(T& value)
    {
        value = {};
        if (const auto bytes = Take(sizeof(T)); !bytes.empty()) std::memcpy(&value, bytes.data(), sizeof(T));
    }
    void Read(std::string& text)
    {
        const auto bytes = Take(ReadCount(1));
        text.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }
    void Read(std::vector<Rgb>& colors)
    {
        colors.resize(ReadCount(3));
        for (Rgb& color : colors) {
            Read(color.r);
            Read(color.g);
            Read(color.b);
        }
    }
    // How many items follow. Never more than there can be, so nobody can make us reserve a lot of memory.
    size_t ReadCount(size_t itemSize)
    {
        uint32_t count = 0;
        Read(count);
        if (count > rest_.size() / itemSize) {
            good_ = false;
            return 0;
        }
        return count;
    }
    bool Finished() const { return good_ && rest_.empty(); }

private:
    std::span<const std::byte> Take(size_t size)
    {
        if (!good_ || size > rest_.size()) {
            good_ = false;
            return {};
        }
        const auto bytes = rest_.first(size);
        rest_ = rest_.subspan(size);
        return bytes;
    }

    std::span<const std::byte> rest_;
    bool good_ = true;
};

// Lists the fields of a picture once, for both directions.
void ForNumbers(auto& picture, auto&& use)
{
    use(picture.width);
    use(picture.height);
    use(picture.cycles);
    use(picture.seconds);
    use(picture.sound.bass);
    use(picture.sound.loudness);
    for (auto& tone : picture.sound.tones) use(tone);
}

} // namespace

std::vector<std::byte> ToBytes(const ScriptRequest& request)
{
    Writer writer;
    writer.Add(static_cast<uint8_t>(request.index()));
    if (const auto* load = std::get_if<LoadScript>(&request)) {
        writer.Add(load->script);
        writer.Add(load->text);
    } else if (const auto* forget = std::get_if<ForgetScript>(&request)) {
        writer.Add(forget->script);
    } else if (const auto* draw = std::get_if<DrawScript>(&request)) {
        writer.Add(draw->script);
        writer.Add(draw->zone);
        ForNumbers(draw->picture, [&](double value) { writer.Add(value); });
        writer.Add(draw->picture.colors);
        writer.Add(draw->picture.screen);
        writer.Add(static_cast<uint32_t>(draw->picture.leds.size()));
        for (const ScriptLed& led : draw->picture.leds) {
            writer.Add(led.x);
            writer.Add(led.y);
            writer.Add(led.name);
        }
    }
    return writer.Take();
}

std::vector<std::byte> ToBytes(const ScriptAnswer& answer)
{
    Writer writer;
    writer.Add(static_cast<uint8_t>(answer.result));
    writer.Add(answer.error);
    writer.Add(answer.colors);
    return writer.Take();
}

std::optional<ScriptRequest> ParseRequest(std::span<const std::byte> bytes)
{
    Reader reader(bytes);
    uint8_t kind = 0;
    reader.Read(kind);
    ScriptRequest request;
    if (kind == 0) {
        LoadScript load;
        reader.Read(load.script);
        reader.Read(load.text);
        request = std::move(load);
    } else if (kind == 1) {
        ForgetScript forget;
        reader.Read(forget.script);
        request = forget;
    } else if (kind == 2) {
        DrawScript draw;
        reader.Read(draw.script);
        reader.Read(draw.zone);
        ForNumbers(draw.picture, [&](double& value) { reader.Read(value); });
        reader.Read(draw.picture.colors);
        reader.Read(draw.picture.screen);
        draw.picture.leds.resize(reader.ReadCount(2 * sizeof(double) + sizeof(uint32_t)));
        for (ScriptLed& led : draw.picture.leds) {
            reader.Read(led.x);
            reader.Read(led.y);
            reader.Read(led.name);
        }
        request = std::move(draw);
    } else {
        return std::nullopt;
    }
    return reader.Finished() ? std::optional(std::move(request)) : std::nullopt;
}

std::optional<ScriptAnswer> ParseAnswer(std::span<const std::byte> bytes, size_t leds)
{
    Reader reader(bytes);
    uint8_t result = 0;
    ScriptAnswer answer;
    reader.Read(result);
    reader.Read(answer.error);
    reader.Read(answer.colors);
    if (!reader.Finished() || result > static_cast<uint8_t>(ScriptAnswer::Result::TooSlow)) return std::nullopt;
    answer.result = static_cast<ScriptAnswer::Result>(result);
    if (answer.colors.size() != (answer.result == ScriptAnswer::Result::Ok ? leds : 0)) return std::nullopt;
    if (answer.error.size() > 1000) answer.error.resize(1000);
    return answer;
}

} // namespace tidal
