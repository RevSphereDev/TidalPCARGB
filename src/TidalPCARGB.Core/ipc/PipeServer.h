#pragma once
#include "common/Win32.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace tidal {

// Receives messages from the pipe. Called from the server's own thread, so it must not block.
class PipeHandler {
public:
    virtual ~PipeHandler() = default;
    virtual std::string OnMessage(uint32_t client, std::string_view message) = 0; // Returns the reply.
    virtual void OnDisconnect(uint32_t client) = 0;
};

// Named pipe server for clients on this PC.
//
// Every message, in both directions, is a 4-byte little-endian length followed by that many bytes
// of UTF-8 text.
class PipeServer {
public:
    static constexpr size_t kMaxMessage = 1024 * 1024;
    static constexpr size_t kMaxClients = 8;

    explicit PipeServer(PipeHandler& handler);
    ~PipeServer();
    PipeServer(const PipeServer&) = delete;
    PipeServer& operator=(const PipeServer&) = delete;

    // `name` is a full pipe path. Fails when the name is taken: then another instance is running.
    bool Start(const std::wstring& name, std::string& error);

    // Send from any thread. Never blocks. A droppable message is skipped when the client has not
    // even read the previous ones yet, so a slow client gets fewer preview frames, not late ones.
    void Send(uint32_t client, std::string message, bool droppable);
    void Broadcast(std::string message, uint32_t except = 0);

private:
    struct Client;
    struct Outgoing {
        uint32_t client; // 0 = everyone
        uint32_t except;
        bool droppable;
        std::string message;
    };

    UniqueHandle CreateInstance(bool first) const;
    void Run();
    void Listen();
    void Accept();
    void Deliver();
    void Queue(Client& client, std::string_view message);
    void BeginRead(Client& client);
    void FinishRead(Client& client);
    void BeginWrite(Client& client);
    void FinishWrite(Client& client);

    PipeHandler& handler_;
    std::wstring name_;
    UniqueHandle stop_{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    UniqueHandle wake_{::CreateEventW(nullptr, FALSE, FALSE, nullptr)};

    // Used only by the server thread once it runs.
    UniqueHandle listener_;
    UniqueHandle connected_{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED connect_{};
    bool listening_ = false;
    bool connectedEarly_ = false; // A client came before we listened. Windows leaves connect_ unfinished then.
    uint32_t lastClientId_ = 0;
    std::vector<std::unique_ptr<Client>> clients_;

    std::mutex mutex_;
    std::vector<Outgoing> outgoing_; // Guarded by mutex_
    std::thread thread_;
};

} // namespace tidal
