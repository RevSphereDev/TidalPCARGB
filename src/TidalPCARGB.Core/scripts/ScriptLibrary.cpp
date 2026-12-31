#include "scripts/ScriptLibrary.h"

#include "common/Log.h"
#include "engine/SettingsJson.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace tidal {

namespace {

using nlohmann::json;

constexpr int kMaxStrikes = 3;
constexpr int kGoodPicturesToForget = 200; // Then the strikes no longer count.
constexpr size_t kMaxEffects = 200;        // Per folder
constexpr size_t kMaxText = 60;
constexpr uint32_t kMaxFileSize = 256 * 1024;
constexpr DWORD kQuietTime = 300; // An editor writes a file in several steps.
constexpr size_t kPreviewLeds = 8;

struct BadEffect {
    std::string reason;
};

const json& Field(const json& object, const char* key)
{
    const auto found = object.find(key);
    if (found == object.end()) throw BadEffect{std::format("effect.json: \"{}\" is missing", key)};
    return *found;
}

std::string Text(const json& object, const char* key)
{
    const json& value = Field(object, key);
    if (!value.is_string() || value.get_ref<const std::string&>().empty() ||
        value.get_ref<const std::string&>().size() > kMaxText) {
        throw BadEffect{std::format("effect.json: \"{}\" must be a text of 1 to {} letters", key, kMaxText)};
    }
    return value.get<std::string>();
}

bool YesNo(const json& object, const char* key, bool fallback)
{
    if (!object.contains(key)) return fallback;
    if (!object[key].is_boolean()) throw BadEffect{std::format("effect.json: \"{}\" must be true or false", key)};
    return object[key].get<bool>();
}

bool IsEffectId(std::wstring_view name)
{
    return IsScriptId(Narrow(name));
}

std::wstring FinalPath(HANDLE file)
{
    std::wstring path(32768, L'\0');
    const DWORD length = ::GetFinalPathNameByHandleW(file, path.data(), static_cast<DWORD>(path.size()), 0);
    path.resize(length < path.size() ? length : 0);
    return path;
}

UniqueHandle OpenWithoutLinks(const std::filesystem::path& path, bool folder)
{
    UniqueHandle file(::CreateFileW(path.c_str(), folder ? FILE_READ_ATTRIBUTES : GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT | (folder ? FILE_FLAG_BACKUP_SEMANTICS : 0), nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!IsValid(file) || ::GetFileType(file.get()) != FILE_TYPE_DISK || !::GetFileInformationByHandle(file.get(), &info)) {
        return {};
    }
    const bool isFolder = (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (isFolder != folder || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return {};
    // A file with a second name somewhere else could be one that the user is not allowed to read.
    if (!folder && info.nNumberOfLinks != 1) return {};
    return file;
}

// Reads <root>/<id>/<name>. `root` is the final path of the folder with the effects.
std::string ReadEffectFile(const std::filesystem::path& folder, const std::wstring& root, const std::wstring& id,
                           const wchar_t* name)
{
    const std::string shown = Narrow(name);
    const UniqueHandle file = OpenWithoutLinks(folder / id / name, /*folder*/ false);
    if (!file) throw BadEffect{std::format("There is no {}, or it is a link", shown)};
    // Its folder can be a link too, even one that was made a moment ago. So the opened file itself is checked.
    const std::wstring expected = std::format(L"{}\\{}\\{}", root, id, name);
    const std::wstring actual = FinalPath(file.get());
    if (::CompareStringOrdinal(actual.c_str(), -1, expected.c_str(), -1, TRUE) != CSTR_EQUAL) {
        throw BadEffect{std::format("{} is not in this folder", shown)};
    }
    LARGE_INTEGER size{};
    if (!::GetFileSizeEx(file.get(), &size) || size.QuadPart > kMaxFileSize) {
        throw BadEffect{std::format("{} is larger than {} KB", shown, kMaxFileSize / 1024)};
    }
    std::string text(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    if (!::ReadFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &read, nullptr)) {
        throw BadEffect{std::format("{} cannot be read", shown)};
    }
    text.resize(read);
    if (text.starts_with("\xEF\xBB\xBF")) text.erase(0, 3); // Some editors put this mark at the start.
    return text;
}

SoundLevels PreviewSound()
{
    SoundLevels sound{.bass = 0.8, .loudness = 0.6};
    for (size_t i = 0; i < sound.tones.size(); ++i) sound.tones[i] = 0.5 + 0.4 * std::sin(static_cast<double>(i));
    return sound;
}

// From red on the left to blue on the right, darker at the bottom
ScreenColors PreviewScreen()
{
    ScreenColors screen;
    for (size_t i = 0; i < ScreenColors::kCount; ++i) {
        const double x = static_cast<double>(i % ScreenColors::kColumns) / (ScreenColors::kColumns - 1);
        const double y = static_cast<double>(i / ScreenColors::kColumns) / (ScreenColors::kRows - 1);
        screen.cells[i] = FromHsv(240 * x, 1, 1 - 0.7 * y);
    }
    return screen;
}

} // namespace

std::string ParseEffectFile(std::string_view text, ScriptInfo& info)
{
    try {
        const json root = ParseJson(text);
        if (!root.is_object()) throw BadEffect{"effect.json is not a JSON object"};
        for (const auto& [key, value] : root.items()) {
            constexpr std::string_view kKnown[]{"name", "author", "colors", "animated", "directional", "sound", "screen"};
            if (std::ranges::find(kKnown, key) == std::end(kKnown)) {
                throw BadEffect{std::format("effect.json: \"{}\" does not belong here", key)};
            }
        }
        info.name = Text(root, "name");
        info.author = Text(root, "author");
        const json& colors = Field(root, "colors");
        if (!colors.is_number_unsigned() || colors.get<uint64_t>() > kMaxScriptColors) {
            throw BadEffect{std::format("effect.json: \"colors\" must be a whole number from 0 to {}", kMaxScriptColors)};
        }
        info.colors = colors.get<int>();
        info.animated = YesNo(root, "animated", true);
        info.directional = YesNo(root, "directional", false);
        info.sound = YesNo(root, "sound", false);
        info.screen = YesNo(root, "screen", false);
        return {};
    } catch (const BadEffect& bad) {
        return bad.reason;
    }
}

ScriptLibrary::ScriptLibrary(std::filesystem::path programFolder, std::filesystem::path userFolder,
                             std::filesystem::path hostProgram, std::wstring sandboxName)
    : programFolder_(std::move(programFolder)),
      userFolder_(std::move(userFolder)),
      host_(std::move(hostProgram), std::move(sandboxName))
{
    Reload();
}

ScriptLibrary::~ScriptLibrary()
{
    Stop();
}

void ScriptLibrary::Watch(std::function<void()> onChanged)
{
    {
        const std::scoped_lock lock(mutex_);
        onChanged_ = onChanged;
    }
    watcher_ = std::thread([this, onChanged = std::move(onChanged)] { RunWatch(onChanged); });
}

void ScriptLibrary::Stop()
{
    ::SetEvent(stop_.get());
    if (watcher_.joinable()) watcher_.join();
    const std::scoped_lock lock(mutex_);
    onChanged_ = nullptr;
}

void ScriptLibrary::RunWatch(const std::function<void()>& onChanged)
{
    constexpr DWORD kChanges = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE |
                               FILE_NOTIFY_CHANGE_SIZE;
    if (!OpenWithoutLinks(userFolder_, /*folder*/ true)) return;
    const HANDLE change = ::FindFirstChangeNotificationW(userFolder_.c_str(), TRUE, kChanges);
    if (change == INVALID_HANDLE_VALUE) {
        LogWarning("Changes of effects are only noticed after a restart: {}", Win32Message(::GetLastError()));
        return;
    }
    const HANDLE handles[]{stop_.get(), change};
    bool changed = true; // Something may have happened since the effects were loaded.
    for (;;) {
        const DWORD result = ::WaitForMultipleObjects(2, handles, FALSE, changed ? kQuietTime : INFINITE);
        if (result == WAIT_OBJECT_0 + 1) {
            changed = true;
            if (!::FindNextChangeNotification(change)) break;
        } else if (result == WAIT_TIMEOUT) {
            changed = false;
            if (Reload()) onChanged();
        } else {
            break;
        }
    }
    ::FindCloseChangeNotification(change);
}

// True when something is different now.
bool ScriptLibrary::Reload()
{
    Effects old;
    {
        const std::scoped_lock lock(mutex_);
        old = effects_;
    }
    Effects effects;
    AddFolder(userFolder_, old, effects); // First, because these replace the others.
    AddFolder(programFolder_, old, effects);

    const bool same = std::ranges::equal(old, effects);
    {
        const std::scoped_lock lock(mutex_);
        effects_ = effects;
    }
    for (const auto& [id, effect] : old) {
        const auto now = effects.find(id);
        if (effect->number != 0 && (now == effects.end() || now->second != effect)) host_.Forget(effect->number);
    }
    return !same;
}

// Only the constructor and then the watcher call this, never both.
void ScriptLibrary::AddFolder(const std::filesystem::path& folder, const Effects& old, Effects& effects)
{
    const UniqueHandle root = OpenWithoutLinks(folder, /*folder*/ true);
    if (!root) return;
    const std::wstring rootPath = FinalPath(root.get());

    size_t count = 0;
    std::error_code error;
    for (std::filesystem::directory_iterator entry(folder, error), end; !error && entry != end; entry.increment(error)) {
        const std::wstring name = entry->path().filename().native();
        std::error_code ignored;
        if (!IsEffectId(name) || !entry->is_directory(ignored)) continue;
        if (++count > kMaxEffects) {
            LogWarning("Only the first {} effects in {} are used", kMaxEffects, Narrow(folder.native()));
            return;
        }
        if (effects.contains(Narrow(name))) continue;
        auto effect = std::make_shared<Effect>();
        effect->info.id = Narrow(name);
        effect->info.name = effect->info.id;
        try {
            effect->file = ReadEffectFile(folder, rootPath, name, L"effect.json");
            effect->script = ReadEffectFile(folder, rootPath, name, L"effect.lua");
            effect->info.problem = ParseEffectFile(effect->file, effect->info);
        } catch (const BadEffect& bad) {
            effect->info.problem = bad.reason;
        }

        // One that did not change keeps running as it is.
        const auto before = old.find(effect->info.id);
        if (before != old.end() && before->second->file == effect->file && before->second->script == effect->script &&
            (before->second->number != 0 || before->second->info == effect->info)) {
            effects[effect->info.id] = before->second;
            continue;
        }
        if (effect->info.problem.empty()) {
            effect->number = ++lastNumber_;
            MakePreview(*effect);
        }
        if (!effect->info.problem.empty()) LogWarning("The effect {}: {}", effect->info.id, effect->info.problem);
        effects[effect->info.id] = std::move(effect);
    }
}

// Also shows whether the script works at all.
void ScriptLibrary::MakePreview(Effect& effect)
{
    constexpr int kPictures = 40; // Some effects need time until there is something to see.
    constexpr double kSecondsPerPicture = 0.05;
    const std::vector<LedInfo> strip = MakeStrip(kPreviewLeds);
    const SoundLevels sound = PreviewSound();
    const ScreenColors screen = PreviewScreen();
    const ZoneSettings settings{.effect = EffectId::Script, .script = effect.info.id};
    int strikes = 0;
    for (int i = 0; i < kPictures; ++i) {
        const double seconds = i * kSecondsPerPicture;
        ScriptAnswer answer = Draw(effect, settings, "preview", strip, seconds * CyclesPerSecond(settings.speed), seconds, sound, screen);
        if (answer.result == ScriptAnswer::Result::Ok) {
            effect.info.preview = std::move(answer.colors);
        } else if (answer.result != ScriptAnswer::Result::TooSlow || ++strikes == kMaxStrikes) {
            effect.info.problem = std::move(answer.error);
            effect.info.preview.clear();
            return;
        }
    }
}

std::vector<ScriptInfo> ScriptLibrary::List() const
{
    const std::scoped_lock lock(mutex_);
    std::vector<ScriptInfo> list;
    for (const auto& [id, effect] : effects_) list.push_back(effect->info);
    return list;
}

std::optional<ScriptInfo> ScriptLibrary::Find(std::string_view id) const
{
    const std::scoped_lock lock(mutex_);
    const auto found = effects_.find(id);
    return found == effects_.end() ? std::nullopt : std::optional(found->second->info);
}

std::string ScriptLibrary::Folder() const
{
    return Narrow(userFolder_.native());
}

ScriptAnswer ScriptLibrary::Draw(const Effect& effect, const ZoneSettings& settings, const std::string& zone,
                                 std::span<const LedInfo> leds, double cycles, double seconds, const SoundLevels& sound,
                                 const ScreenColors& screen)
{
    ScriptPicture picture{.cycles = cycles, .seconds = seconds, .sound = sound};
    const auto [left, right] = std::ranges::minmax(leds, {}, &LedInfo::x);
    const auto [top, bottom] = std::ranges::minmax(leds, {}, &LedInfo::y);
    picture.width = right.x - left.x;
    picture.height = bottom.y - top.y;
    for (const LedInfo& led : leds) {
        const double x = picture.width > 0 ? (led.x - left.x) / picture.width : 0;
        picture.leds.push_back({.name = led.name,
                                .x = settings.reverse && picture.width > 0 ? 1 - x : x,
                                .y = picture.height > 0 ? (led.y - top.y) / picture.height : 0});
    }
    if (effect.info.screen) picture.screen.assign(screen.cells.begin(), screen.cells.end());
    for (int i = 0; i < effect.info.colors; ++i) {
        const auto index = std::min(static_cast<size_t>(i), settings.colors.size() - 1);
        picture.colors.push_back(settings.colors.empty() ? kWhite : settings.colors[index]);
    }
    return host_.Draw(effect.number, effect.script, zone, std::move(picture));
}

std::optional<std::vector<Rgb>> ScriptLibrary::Render(const ZoneSettings& settings, const std::string& zone,
                                                      std::span<const LedInfo> leds, double cycles, double seconds,
                                                      const SoundLevels& sound, const ScreenColors& screen)
{
    std::shared_ptr<Effect> effect;
    {
        const std::scoped_lock lock(mutex_);
        const auto found = effects_.find(settings.script);
        if (found == effects_.end() || !found->second->info.problem.empty()) return std::nullopt;
        effect = found->second;
    }
    if (leds.empty()) return std::vector<Rgb>{};
    ScriptAnswer answer = Draw(*effect, settings, zone, leds, cycles, seconds, sound, screen);

    std::function<void()> onChanged;
    std::vector<Rgb> last;
    {
        const std::scoped_lock lock(mutex_);
        if (answer.result == ScriptAnswer::Result::Ok) {
            if (effect->strikes > 0 && ++effect->goodPictures >= kGoodPicturesToForget) effect->strikes = 0;
            effect->last[zone] = answer.colors;
            return std::move(answer.colors);
        }
        if (!effect->info.problem.empty()) return std::nullopt; // Another zone was faster.
        effect->goodPictures = 0;
        if (answer.result == ScriptAnswer::Result::TooSlow && ++effect->strikes < kMaxStrikes) {
            // One slow picture can also mean that the PC is busy.
            last = effect->last[zone];
            last.resize(leds.size());
            return last;
        }
        effect->info.problem = std::move(answer.error);
        onChanged = onChanged_;
    }
    LogWarning("The effect {} was stopped: {}", settings.script, Find(settings.script).value_or(ScriptInfo{}).problem);
    if (onChanged) onChanged();
    return std::nullopt;
}

} // namespace tidal
