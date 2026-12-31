#include "scripts/LuaScript.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

extern "C" {
#include <lua/lauxlib.h>
#include <lua/lua.h>
#include <lua/lualib.h>
}

namespace tidal {

namespace {

// Lua reports an error by jumping out of the running function, without calling destructors. So no function below
// that Lua calls may own anything.

using Clock = std::chrono::steady_clock;

constexpr int kStepsBetweenChecks = 1000;
constexpr size_t kMaxError = 300;

// Their addresses are keys for tables that the script cannot see.
char kNowKey;
char kLedsKey;

struct Job {
    const std::string* text = nullptr; // Not null for the first picture
    const ScriptPicture* picture = nullptr;
    bool newLeds = false;
    Rgb* colors = nullptr;
    Clock::time_point end;
    bool tooSlow = false;
};

Job*& CurrentJob(lua_State* L)
{
    return *static_cast<Job**>(lua_getextraspace(L));
}

void* Allocate(void* user, void* block, size_t oldSize, size_t newSize)
{
    auto& used = *static_cast<size_t*>(user);
    if (block == nullptr) oldSize = 0; // Then it tells what the block is for.
    if (newSize == 0) {
        std::free(block);
        used -= oldSize;
        return nullptr;
    }
    if (newSize > oldSize && used + (newSize - oldSize) > LuaScript::kMaxMemory) return nullptr;
    void* result = std::realloc(block, newSize);
    if (result != nullptr) used = used - oldSize + newSize;
    return result;
}

void CheckTime(lua_State* L, lua_Debug*)
{
    Job& job = *CurrentJob(L);
    if (Clock::now() < job.end) return;
    // From now on every step fails, so the script cannot catch this with pcall and go on.
    job.tooSlow = true;
    lua_sethook(L, CheckTime, LUA_MASKCOUNT, 1);
    luaL_error(L, "too slow");
}

double Number(lua_State* L, int index)
{
    const double value = luaL_checknumber(L, index);
    return std::isfinite(value) ? value : 0;
}

double Part(lua_State* L, int index, double fallback)
{
    return lua_isnoneornil(L, index) ? fallback : std::clamp(Number(L, index), 0.0, 1.0);
}

Rgb ColorAt(lua_State* L, int index)
{
    const lua_Integer value = luaL_checkinteger(L, index);
    luaL_argcheck(L, value >= 0 && value <= 0xFFFFFF, index, "not a color");
    return {static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
}

int PushColor(lua_State* L, Rgb color)
{
    lua_pushinteger(L, (color.r << 16) | (color.g << 8) | color.b);
    return 1;
}

int MakeRgb(lua_State* L)
{
    uint8_t channels[3]{};
    for (int i = 0; i < 3; ++i) channels[i] = static_cast<uint8_t>(std::lround(std::clamp(Number(L, i + 1), 0.0, 255.0)));
    return PushColor(L, {channels[0], channels[1], channels[2]});
}

int MakeHsv(lua_State* L)
{
    return PushColor(L, FromHsv(std::fmod(Number(L, 1), 360), Part(L, 2, 1), Part(L, 3, 1)));
}

int Mix(lua_State* L)
{
    return PushColor(L, Lerp(ColorAt(L, 1), ColorAt(L, 2), std::clamp(Number(L, 3), 0.0, 1.0)));
}

int Dim(lua_State* L)
{
    return PushColor(L, Scale(ColorAt(L, 1), std::clamp(Number(L, 2), 0.0, 1.0)));
}

// screen(x, y): the color of the screen there
int ScreenAt(lua_State* L)
{
    const std::vector<Rgb>& cells = CurrentJob(L)->picture->screen;
    if (cells.size() != ScreenColors::kCount) return luaL_error(L, "screen() needs \"screen\": true in effect.json");
    const auto cell = [&](int index, size_t count) {
        return std::min(static_cast<size_t>(Part(L, index, 0) * static_cast<double>(count)), count - 1);
    };
    const size_t column = cell(1, ScreenColors::kColumns);
    return PushColor(L, cells[cell(2, ScreenColors::kRows) * ScreenColors::kColumns + column]);
}

void SetNumber(lua_State* L, const char* name, double value)
{
    lua_pushnumber(L, value);
    lua_setfield(L, -2, name);
}

void Remove(lua_State* L, const char* name)
{
    lua_pushnil(L);
    lua_setfield(L, -2, name);
}

void OpenLibraries(lua_State* L)
{
    luaL_requiref(L, LUA_GNAME, luaopen_base, 1); // Stays on the stack for Remove, like each of these.
    // While an error handler of xpcall runs, Lua does not count steps. So one that never ends could not be stopped.
    for (const char* name : {"load", "loadfile", "dofile", "collectgarbage", "print", "warn", "xpcall"}) Remove(L, name);
    luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
    Remove(L, "dump");
    luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
    luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
    luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_settop(L, 0);
    lua_register(L, "rgb", MakeRgb);
    lua_register(L, "hsv", MakeHsv);
    lua_register(L, "mix", Mix);
    lua_register(L, "dim", Dim);
    lua_register(L, "screen", ScreenAt);

    lua_newtable(L); // now, now.colors, now.sound and now.sound.tones
    lua_newtable(L);
    lua_setfield(L, -2, "colors");
    lua_newtable(L);
    lua_newtable(L);
    lua_setfield(L, -2, "tones");
    lua_setfield(L, -2, "sound");
    lua_rawsetp(L, LUA_REGISTRYINDEX, &kNowKey);
}

void PushLeds(lua_State* L, const std::vector<ScriptLed>& leds)
{
    lua_createtable(L, static_cast<int>(leds.size()), 0);
    for (size_t i = 0; i < leds.size(); ++i) {
        lua_createtable(L, 0, 5);
        lua_pushinteger(L, static_cast<lua_Integer>(i + 1));
        lua_setfield(L, -2, "index");
        lua_pushinteger(L, static_cast<lua_Integer>(leds.size()));
        lua_setfield(L, -2, "count");
        lua_pushlstring(L, leds[i].name.data(), leds[i].name.size());
        lua_setfield(L, -2, "name");
        SetNumber(L, "x", leds[i].x);
        SetNumber(L, "y", leds[i].y);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
}

// Leaves the table on the stack. The script keeps getting the same one, so it does not become garbage each time.
void PushNow(lua_State* L, const ScriptPicture& picture)
{
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kNowKey);
    SetNumber(L, "cycles", picture.cycles);
    SetNumber(L, "seconds", picture.seconds);
    SetNumber(L, "width", picture.width);
    SetNumber(L, "height", picture.height);

    lua_getfield(L, -1, "colors");
    luaL_checktype(L, -1, LUA_TTABLE);
    for (size_t i = 0; i < picture.colors.size(); ++i) {
        PushColor(L, picture.colors[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    lua_pop(L, 1);

    lua_getfield(L, -1, "sound");
    luaL_checktype(L, -1, LUA_TTABLE);
    SetNumber(L, "bass", picture.sound.bass);
    SetNumber(L, "loudness", picture.sound.loudness);
    lua_getfield(L, -1, "tones");
    luaL_checktype(L, -1, LUA_TTABLE);
    for (size_t i = 0; i < picture.sound.tones.size(); ++i) {
        lua_pushnumber(L, picture.sound.tones[i]);
        lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
    }
    lua_pop(L, 2);
}

int DrawPicture(lua_State* L)
{
    const Job& job = *CurrentJob(L);
    if (job.text != nullptr) {
        OpenLibraries(L);
        // "t": only text. Compiled code could break out of Lua.
        if (luaL_loadbufferx(L, job.text->data(), job.text->size(), "=effect.lua", "t") != LUA_OK) return lua_error(L);
        lua_call(L, 0, 0);
    }
    if (job.newLeds) {
        PushLeds(L, job.picture->leds);
        lua_rawsetp(L, LUA_REGISTRYINDEX, &kLedsKey);
    }
    lua_settop(L, 0);
    PushNow(L, *job.picture);                          // 1
    lua_rawgetp(L, LUA_REGISTRYINDEX, &kLedsKey);      // 2
    if (lua_getglobal(L, "frame") != LUA_TNIL) {       // 3
        lua_pushvalue(L, 1);
        lua_call(L, 1, 0);
    }
    lua_settop(L, 2);
    if (lua_getglobal(L, "color") != LUA_TFUNCTION) {  // 3
        return luaL_error(L, "effect.lua has no function color(led, now)");
    }
    for (size_t i = 0; i < job.picture->leds.size(); ++i) {
        lua_pushvalue(L, 3);
        lua_rawgeti(L, 2, static_cast<lua_Integer>(i + 1));
        lua_pushvalue(L, 1);
        lua_call(L, 2, 1);
        int isInteger = 0;
        const lua_Integer value = lua_tointegerx(L, -1, &isInteger);
        if (isInteger == 0 || value < 0 || value > 0xFFFFFF) {
            return luaL_error(L, "effect.lua: color() must return a color, for example rgb(255, 0, 0)");
        }
        job.colors[i] = ColorAt(L, -1);
        lua_pop(L, 1);
    }
    return 0;
}

} // namespace

void LuaScript::Closer::operator()(lua_State* state) const noexcept
{
    lua_sethook(state, nullptr, 0, 0); // There is no job any more.
    lua_close(state);
}

LuaScript::LuaScript(std::string text) : text_(std::move(text)) {}

LuaScript::~LuaScript() = default;

ScriptAnswer LuaScript::Draw(const ScriptPicture& picture)
{
    ScriptAnswer answer{.colors = std::vector<Rgb>(picture.leds.size())};
    Job job{.picture = &picture, .colors = answer.colors.data(), .end = Clock::now() + kMaxTime};
    if (!state_) {
        state_.reset(lua_newstate(Allocate, &memory_));
        if (!state_) return {.result = ScriptAnswer::Result::Error, .error = "not enough memory"};
        job.text = &text_;
    }
    if (job.text != nullptr || leds_ != picture.leds) {
        job.newLeds = true;
        leds_ = picture.leds;
    }

    lua_State* L = state_.get();
    CurrentJob(L) = &job;
    lua_sethook(L, CheckTime, LUA_MASKCOUNT, kStepsBetweenChecks);
    lua_settop(L, 0);
    lua_pushcfunction(L, DrawPicture); // A plain function needs no memory, so this cannot fail.
    if (lua_pcall(L, 0, 0, 0) == LUA_OK) return answer;

    answer.colors.clear();
    answer.result = job.tooSlow ? ScriptAnswer::Result::TooSlow : ScriptAnswer::Result::Error;
    if (job.tooSlow) {
        answer.error = "It is too slow.";
    } else if (lua_type(L, -1) == LUA_TSTRING) {
        size_t length = 0;
        const char* message = lua_tolstring(L, -1, &length);
        answer.error.assign(message, std::min(length, kMaxError));
    } else {
        answer.error = "Unknown error";
    }
    state_.reset();
    return answer;
}

} // namespace tidal
