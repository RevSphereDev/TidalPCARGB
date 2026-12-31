#include "FakeDevice.h"
#include "FakeScripts.h"
#include "FakeSignals.h"
#include "Test.h"
#include "engine/SettingsJson.h"
#include "ipc/Api.h"
#include "ipc/PipeServer.h"

#include <atomic>
#include <cstring>

using namespace tidal;
using namespace std::chrono_literals;

namespace {

std::wstring UniqueName()
{
    static std::atomic<int> counter = 0;
    return std::format(L"\\\\.\\pipe\\TidalPCARGB.Tests.{}.{}", ::GetCurrentProcessId(), ++counter);
}

class EchoHandler final : public PipeHandler {
public:
    std::string OnMessage(uint32_t, std::string_view message) override { return "echo:" + std::string(message); }
    void OnDisconnect(uint32_t) override { ++left; }
    std::atomic<int> left = 0;
};

std::string Pack(std::string_view message)
{
    const auto length = static_cast<uint32_t>(message.size());
    std::string packet(4, '\0');
    std::memcpy(packet.data(), &length, 4);
    return packet + std::string(message);
}

class TestClient {
public:
    // Opens the pipe with exactly the rights that a normal user gets.
    explicit TestClient(const std::wstring& name)
    {
        WaitFor([&] {
            pipe_.reset(::CreateFileW(name.c_str(), 0x0012019B, 0, nullptr, OPEN_EXISTING, 0, nullptr));
            return IsValid(pipe_) || ::GetLastError() != ERROR_PIPE_BUSY;
        }, 1s);
    }
    bool Connected() const { return IsValid(pipe_); }

    bool SendRaw(std::string_view bytes)
    {
        DWORD written = 0;
        return ::WriteFile(pipe_.get(), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
               written == bytes.size();
    }

    // Empty when the server closed the connection.
    std::string Receive()
    {
        uint32_t length = 0;
        if (!ReadAll(reinterpret_cast<char*>(&length), 4)) return {};
        std::string message(length, '\0');
        return ReadAll(message.data(), length) ? message : std::string{};
    }

    std::string Ask(std::string_view message) { return SendRaw(Pack(message)) ? Receive() : std::string{}; }

private:
    bool ReadAll(char* data, DWORD size)
    {
        while (size > 0) {
            DWORD received = 0;
            if (!::ReadFile(pipe_.get(), data, size, &received, nullptr) || received == 0) return false;
            data += received;
            size -= received;
        }
        return true;
    }

    UniqueHandle pipe_;
};

bool Has(std::string_view text, std::string_view part)
{
    return text.find(part) != std::string_view::npos;
}

struct EchoServer {
    EchoHandler handler;
    PipeServer server{handler};
    std::wstring name = UniqueName();
    EchoServer()
    {
        std::string error;
        if (!server.Start(name, error)) Fail(__FILE__, __LINE__, error);
    }
};

} // namespace

TEST(Pipe_answers_messages_however_they_are_cut)
{
    EchoServer echo;
    TestClient client(echo.name);
    CHECK_EQUAL(client.Ask("hello"), "echo:hello");

    client.SendRaw(Pack("one") + Pack("two") + Pack("three")); // Three at once
    CHECK_EQUAL(client.Receive(), "echo:one");
    CHECK_EQUAL(client.Receive(), "echo:two");
    CHECK_EQUAL(client.Receive(), "echo:three");

    for (const char byte : Pack("slow")) { // Byte by byte
        client.SendRaw({&byte, 1});
        std::this_thread::sleep_for(2ms);
    }
    CHECK_EQUAL(client.Receive(), "echo:slow");

    const std::string large(PipeServer::kMaxMessage - 5, 'x');
    CHECK(client.Ask(large) == "echo:" + large);
}

TEST(Pipe_survives_clients_that_come_and_go)
{
    EchoServer echo;
    for (int i = 0; i < 300; ++i) {
        TestClient client(echo.name);
        if (i % 3 == 0) client.SendRaw("\x05"); // Leaves in the middle of a message
    }
    CHECK_EQUAL(TestClient(echo.name).Ask("still here"), "echo:still here");
}

TEST(Pipe_disconnects_clients_that_send_nonsense)
{
    EchoServer echo;
    for (const uint32_t length : {0u, static_cast<uint32_t>(PipeServer::kMaxMessage + 1), 0xFFFFFFFFu}) {
        TestClient client(echo.name);
        CHECK(client.Connected());
        client.SendRaw({reinterpret_cast<const char*>(&length), 4});
        CHECK(client.Receive().empty());
    }
    CHECK(WaitFor([&] { return echo.handler.left == 3; }));
    CHECK_EQUAL(TestClient(echo.name).Ask("still fine"), "echo:still fine");
}

TEST(Pipe_allows_only_one_server)
{
    EchoServer echo;
    EchoHandler handler;
    PipeServer second(handler);
    std::string error;
    CHECK(!second.Start(echo.name, error));
    CHECK_EQUAL(error, "TidalPCARGB is already running");
}

TEST(Pipe_limits_the_number_of_clients_and_reuses_free_places)
{
    EchoServer echo;
    std::vector<std::unique_ptr<TestClient>> clients;
    for (size_t i = 0; i < PipeServer::kMaxClients; ++i) {
        clients.push_back(std::make_unique<TestClient>(echo.name));
        CHECK_EQUAL(clients.back()->Ask("hi"), "echo:hi");
    }
    CHECK(!TestClient(echo.name).Connected());
    clients.erase(clients.begin(), clients.begin() + 3);
    CHECK_EQUAL(TestClient(echo.name).Ask("free again"), "echo:free again");
    CHECK_EQUAL(clients[0]->Ask("others are fine"), "echo:others are fine");
}

TEST(Pipe_a_client_that_never_reads_does_not_block_the_others)
{
    EchoServer echo;
    TestClient lazy(echo.name);
    CHECK_EQUAL(lazy.Ask("hi"), "echo:hi");
    TestClient busy(echo.name);
    CHECK_EQUAL(busy.Ask("hi"), "echo:hi");

    // Droppable messages are skipped, so the lazy client stays connected.
    for (int i = 0; i < 2000; ++i) echo.server.Send(1, std::string(10'000, 'f'), /*droppable*/ true);
    CHECK_EQUAL(busy.Ask("quick"), "echo:quick");
    CHECK_EQUAL(echo.handler.left.load(), 0);

    // Important ones pile up. At some point the server lets go of the lazy client.
    std::thread reader([&] { while (!busy.Receive().empty()) {} });
    for (int i = 0; i < 100; ++i) echo.server.Broadcast(std::string(100'000, 'i'), 2);
    CHECK(WaitFor([&] { return echo.handler.left == 1; }));
    echo.server.Broadcast("");
    reader.join();
}

TEST(Pipe_stops_quickly_with_clients_connected)
{
    std::vector<std::unique_ptr<TestClient>> clients;
    const auto start = std::chrono::steady_clock::now();
    {
        EchoServer echo;
        for (int i = 0; i < 3; ++i) clients.push_back(std::make_unique<TestClient>(echo.name));
        clients[0]->Ask("hi");
    }
    CHECK(std::chrono::steady_clock::now() - start < 2s);
    CHECK(clients[0]->Receive().empty());
}

TEST(Pipe_and_api_work_together)
{
    class NoDevices final : public DeviceDirectory {
    public:
        std::vector<OtherDevice> Others() const override { return {}; }
        std::vector<std::string> Rivals() const override { return {}; }
        void RequestScan() override {}
        bool TurnOn(std::string_view) override { return false; }
    } directory;

    LightingEngine engine({});
    engine.AddDevice(std::make_unique<FakeDevice>(std::make_shared<DeviceLog>()));
    FakeSignals signals;
    signals.Set("cpu", 51.5);
    signals.Play({.loudness = 0.25});
    FakeScripts scripts;
    Api api(engine, directory, signals, scripts, {});
    PipeServer server(api);
    api.Attach(&server);
    std::string error;
    const std::wstring name = UniqueName();
    CHECK(server.Start(name, error));

    TestClient first(name);
    TestClient second(name);
    CHECK(Has(second.Ask(R"({"id":1,"method":"hello"})"), "protocol"));

    // The client that makes a change gets the reply, the other one the event.
    CHECK(Has(first.Ask(R"({"id":2,"method":"setMaster","params":{"on":true,"brightness":60}})"), "result"));
    CHECK_EQUAL(second.Receive(), R"({"event":"changed"})");

    // Preview frames
    CHECK(Has(first.Ask(R"({"id":3,"method":"watchFrames","params":{"on":true}})"), "result"));
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) {
        const auto frame = ParseJson(first.Receive());
        CHECK_EQUAL(frame["event"].get<std::string>(), "frame");
        CHECK_EQUAL(frame["devices"]["fake"][0].get<std::string>().size(), 60u); // 10 LEDs, 6 characters each
        CHECK_EQUAL(frame["temperatures"]["cpu"].get<double>(), 51.5);
        CHECK_EQUAL(frame["loudness"].get<double>(), 0.25);
    }
    const auto taken = std::chrono::steady_clock::now() - start;
    CHECK(taken > 350ms && taken < 1500ms); // About 20 per second
    api.Attach(nullptr);
}
