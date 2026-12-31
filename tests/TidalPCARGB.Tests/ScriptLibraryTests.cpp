// These start the real sandbox program, with a sandbox of their own.
#include "FakeDevice.h"
#include "Test.h"
#include "scripts/ScriptLibrary.h"

#include <atomic>
#include <fstream>

using namespace tidal;
using Result = ScriptAnswer::Result;

namespace {

namespace fs = std::filesystem;

const std::string kColorless = R"({"name": "N", "author": "A", "colors": 0})";

std::wstring NewSandboxName()
{
    static int count = 0;
    return std::format(L"TidalPCARGB.Test.{}.{}", ::GetCurrentProcessId(), ++count);
}

fs::path ProgramFolder()
{
    wchar_t path[MAX_PATH]{};
    ::GetModuleFileNameW(nullptr, path, MAX_PATH);
    return fs::path(path).parent_path();
}

fs::path HostProgram()
{
    return ProgramFolder() / L"TidalPCARGB.EffectHost.exe";
}

// Two empty folders for effects, deleted at the end.
struct Folders {
    fs::path root = fs::temp_directory_path() / NewSandboxName();
    fs::path program = root / L"program";
    fs::path user = root / L"user";

    Folders()
    {
        fs::create_directories(program);
        fs::create_directories(user);
    }
    ~Folders()
    {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
};

void Write(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

void WriteEffect(const fs::path& folder, const std::string& script, const std::string& file = kColorless)
{
    Write(folder / L"effect.json", file);
    Write(folder / L"effect.lua", script);
}

bool Contains(const std::string& text, std::string_view part)
{
    return text.find(part) != std::string::npos;
}

ScriptAnswer Draw(ScriptHost& host, uint32_t number, const std::string& script)
{
    return host.Draw(number, script, "zone", {.leds = {{.name = "a"}}});
}

const std::string kGreen = "function color() return rgb(0, 255, 0) end";

// Lua cannot interrupt this search, which would take years.
const std::string kHangs = "function color() string.find(string.rep('a', 60), string.rep('a*', 30) .. 'b') return 0 end";

} // namespace

TEST(Scripts_run_in_a_sandbox_without_rights)
{
    ScriptHost host(HostProgram(), NewSandboxName());
    const ScriptAnswer answer = Draw(host, 1, kGreen);
    CHECK_EQUAL(answer.error, "");
    CHECK(answer.colors == (std::vector<Rgb>{{0, 255, 0}}));

    const UniqueHandle process(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, host.ProcessId()));
    CHECK(IsValid(process));
    HANDLE rawToken = nullptr;
    CHECK(::OpenProcessToken(process.get(), TOKEN_QUERY, &rawToken));
    const UniqueHandle token(rawToken);
    DWORD isContainer = 0;
    DWORD size = 0;
    CHECK(::GetTokenInformation(token.get(), TokenIsAppContainer, &isContainer, sizeof(isContainer), &size));
    CHECK_EQUAL(isContainer, 1u);
    std::vector<std::byte> capabilities(4096);
    CHECK(::GetTokenInformation(token.get(), TokenCapabilities, capabilities.data(), 4096, &size));
    CHECK_EQUAL(reinterpret_cast<const TOKEN_GROUPS*>(capabilities.data())->GroupCount, 0u);
    BOOL limited = FALSE;
    CHECK(::IsProcessInJob(process.get(), nullptr, &limited) && limited);
}

TEST(Sandbox_program_is_started_again_after_a_script_that_hangs)
{
    ScriptHost host(HostProgram(), NewSandboxName());
    CHECK(Draw(host, 1, kGreen).result == Result::Ok);
    const DWORD first = host.ProcessId();
    CHECK(Draw(host, 2, kHangs).result == Result::TooSlow);
    CHECK_EQUAL(host.ProcessId(), 0u);
    CHECK(Draw(host, 1, kGreen).result == Result::Ok);
    CHECK(host.ProcessId() != first);

    const UniqueHandle process(::OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, host.ProcessId()));
    ::TerminateProcess(process.get(), 1);
    ::WaitForSingleObject(process.get(), 5000);
    CHECK(Draw(host, 1, kGreen).result == Result::TooSlow);
    CHECK(Draw(host, 1, kGreen).result == Result::Ok);
}

TEST(Without_the_sandbox_no_script_runs)
{
    ScriptHost host(L"C:\\does-not-exist.exe", NewSandboxName());
    const ScriptAnswer answer = Draw(host, 1, kGreen);
    CHECK(answer.result == Result::NoSandbox);
    CHECK(Contains(answer.error, "did not start"));
}

TEST(Effects_that_come_with_the_program_work)
{
    const Folders folders;
    ScriptLibrary library(ProgramFolder() / L"effects", folders.user, HostProgram(), NewSandboxName());
    CHECK(library.List().size() >= 5);

    std::vector<LedInfo> keyboard;
    for (int i = 0; i < 105; ++i) keyboard.push_back({.name = "Key", .x = 19.0f * (i % 21), .y = 19.0f * (i / 21)});
    for (const ScriptInfo& info : library.List()) {
        if (!info.problem.empty()) throw TestFailure{info.id + ": " + info.problem};
        CHECK(info.preview.size() == 8 && info.preview != std::vector<Rgb>(8));
        for (const auto& leds : {MakeStrip(1), MakeStrip(5), MakeStrip(300), keyboard}) {
            for (const bool reverse : {false, true}) {
                std::vector<Rgb> first;
                bool changes = false;
                for (int i = 0; i < 40; ++i) {
                    const ZoneSettings settings{.effect = EffectId::Script, .reverse = reverse, .script = info.id};
                    SoundLevels sound{.bass = i % 10 / 10.0, .loudness = 0.5};
                    ScreenColors screen;
                    screen.cells.fill({static_cast<uint8_t>(i * 6), 100, 200});
                    const auto colors = library.Render(settings, std::format("{}-{}", leds.size(), reverse), leds, i * 0.05, i * 0.1, sound, screen);
                    if (!colors) throw TestFailure{info.id + ": " + library.Find(info.id)->problem};
                    CHECK_EQUAL(colors->size(), leds.size());
                    if (i == 0) first = *colors;
                    changes = changes || *colors != first;
                }
                if (changes != (info.animated || info.sound || info.screen)) throw TestFailure{info.id + ": \"animated\" is wrong"};
            }
        }
    }
}

TEST(Effect_files_are_checked)
{
    const auto problem = [](std::string_view text) {
        ScriptInfo info;
        return ParseEffectFile(text, info);
    };
    ScriptInfo info;
    CHECK_EQUAL(ParseEffectFile(R"({"name": "N", "author": "A", "colors": 2, "animated": false, "sound": true, "screen": true})", info), "");
    CHECK(info.name == "N" && info.author == "A" && info.colors == 2 && !info.animated && !info.directional && info.sound && info.screen);
    CHECK(Contains(problem("nonsense"), "not a JSON object"));
    CHECK(Contains(problem(R"({"name": "N", "colors": 2})"), "\"author\" is missing"));
    CHECK(Contains(problem(R"({"name": "", "author": "A", "colors": 2})"), "\"name\""));
    CHECK(Contains(problem(R"({"name": "N", "author": "A", "colors": 3})"), "\"colors\""));
    CHECK(Contains(problem(R"({"name": "N", "author": "A", "colors": -1})"), "\"colors\""));
    CHECK(Contains(problem(R"({"name": "N", "author": "A", "colors": 1, "colours": 1})"), "\"colours\""));
    CHECK(Contains(problem(R"({"name": "N", "author": "A", "colors": 1, "sound": 1})"), "\"sound\""));
}

TEST(Effects_with_a_mistake_say_what_is_wrong)
{
    const Folders folders;
    WriteEffect(folders.user / L"good", "\xEF\xBB\xBF" + kGreen);
    WriteEffect(folders.user / L"bad-script", "function color() return what.is.this end");
    WriteEffect(folders.user / L"bad-file", kGreen, "{}");
    WriteEffect(folders.user / L"Not An Id", kGreen);
    WriteEffect(folders.user / L"huge", std::string(300'000, ' '));
    fs::create_directory(folders.user / L"empty");
    ScriptLibrary library(folders.program, folders.user, HostProgram(), NewSandboxName());

    CHECK_EQUAL(library.List().size(), 5u);
    CHECK_EQUAL(library.Find("good")->problem, "");
    CHECK(library.Find("good")->preview == std::vector<Rgb>(8, {0, 255, 0}));
    CHECK(Contains(library.Find("bad-script")->problem, "effect.lua:1:"));
    CHECK(Contains(library.Find("bad-file")->problem, "\"name\" is missing"));
    CHECK(Contains(library.Find("empty")->problem, "effect.json"));
    CHECK(Contains(library.Find("huge")->problem, "larger than 256 KB"));
    CHECK(!library.Find("nobody"));
    CHECK(!library.Render({.effect = EffectId::Script, .script = "bad-script"}, "z", MakeStrip(1), 0, 0, {}, {}));
}

// The service may read files that the user may not.
TEST(Effects_cannot_be_links_to_other_files)
{
    const Folders folders;
    WriteEffect(folders.root / L"secret", "this is a secret");
    Write(folders.user / L"hard-link/effect.json", kColorless);
    CHECK(::CreateHardLinkW((folders.user / L"hard-link/effect.lua").c_str(), (folders.root / L"secret/effect.lua").c_str(), nullptr));
    // A junction needs no rights, unlike a symbolic link.
    const std::wstring command = std::format(L"cmd.exe /c mklink /J \"{}\" \"{}\" >nul", (folders.user / L"junction").native(),
                                             (folders.root / L"secret").native());
    CHECK_EQUAL(::_wsystem(command.c_str()), 0);
    ScriptLibrary library(folders.program, folders.user, HostProgram(), NewSandboxName());
    CHECK(Contains(library.Find("hard-link")->problem, "it is a link"));
    if (const auto junction = library.Find("junction")) CHECK(Contains(junction->problem, "is not in this folder"));

    fs::remove(folders.user / L"junction");
}

TEST(Effects_of_the_user_are_loaded_again_when_they_change)
{
    const Folders folders;
    WriteEffect(folders.program / L"one", kGreen);
    ScriptLibrary library(folders.program, folders.user, HostProgram(), NewSandboxName());
    std::atomic<int> changes = 0;
    library.Watch([&] { ++changes; });
    const auto color = [&] {
        const auto colors = library.Render({.effect = EffectId::Script, .script = "one"}, "z", MakeStrip(1), 0, 0, {}, {});
        return colors ? colors->at(0) : Rgb{9, 9, 9};
    };
    CHECK(color() == Rgb(0, 255, 0));

    WriteEffect(folders.user / L"one", "function color() return rgb(255, 0, 0) end"); // Replaces the other one.
    CHECK(WaitFor([&] { return color() == Rgb(255, 0, 0); }));
    Write(folders.user / L"one/effect.lua", "oops");
    CHECK(WaitFor([&] { return !library.Find("one")->problem.empty(); }));
    CHECK(color() == Rgb(9, 9, 9));
    fs::remove_all(folders.user / L"one");
    CHECK(WaitFor([&] { return color() == Rgb(0, 255, 0); }));
    CHECK(WaitFor([&] { return changes >= 3; }));
}

TEST(Effect_that_is_too_slow_is_stopped_and_the_others_go_on)
{
    const Folders folders;
    WriteEffect(folders.user / L"good", kGreen);
    // Slow only later, so that it passes the first check.
    WriteEffect(folders.user / L"slow", "function color(led, now) while now.seconds > 100 do end return 255 end");
    ScriptLibrary library(folders.program, folders.user, HostProgram(), NewSandboxName());
    std::atomic<int> changes = 0;
    library.Watch([&] { ++changes; });
    const auto draw = [&](const char* id, double seconds) {
        return library.Render({.effect = EffectId::Script, .script = id}, "z", MakeStrip(2), 0, seconds, {}, {});
    };
    CHECK(draw("slow", 1) == std::vector<Rgb>(2, {0, 0, 255}));
    CHECK(draw("slow", 101) == std::vector<Rgb>(2, {0, 0, 255})); // Shows the last picture again.
    CHECK(draw("slow", 102).has_value());
    CHECK(!draw("slow", 103).has_value());
    CHECK_EQUAL(library.Find("slow")->problem, "It is too slow.");
    CHECK(changes >= 1);
    CHECK(!draw("slow", 1).has_value()); // It stays off until its file changes.
    CHECK(draw("good", 104) == std::vector<Rgb>(2, {0, 255, 0}));
}
