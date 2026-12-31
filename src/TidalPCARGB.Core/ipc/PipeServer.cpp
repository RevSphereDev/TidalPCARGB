#include "ipc/PipeServer.h"

#include "common/Log.h"

#include <sddl.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <deque>

namespace tidal {

namespace {

constexpr DWORD kBufferSize = 64 * 1024;
constexpr size_t kLengthBytes = 4;
constexpr size_t kMaxQueuedBytes = 8 * 1024 * 1024;
constexpr size_t kMaxQueuedBeforeDropping = 2;
constexpr DWORD kListenRetryMs = 1000;

// Full access for the system, administrators and whoever runs this program. People logged on at
// this PC may read and write, but not create another instance of the pipe (0x4 is left out of
// their mask): a program that could do that would be able to pose as the service.
constexpr const wchar_t* kAccess = L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;OW)(A;;0x0012019B;;;IU)";

bool IsSignaled(HANDLE event)
{
    return ::WaitForSingleObject(event, 0) == WAIT_OBJECT_0;
}

} // namespace

struct PipeServer::Client {
    uint32_t id = 0;
    UniqueHandle pipe;
    bool gone = false;

    UniqueHandle readDone{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED read{};
    bool reading = false;
    std::array<char, kBufferSize> chunk{};
    std::string input; // Received, but not a complete message yet

    UniqueHandle writeDone{::CreateEventW(nullptr, TRUE, FALSE, nullptr)};
    OVERLAPPED write{};
    bool writing = false;
    std::deque<std::string> output; // The first one is being sent
    size_t outputBytes = 0;

    ~Client()
    {
        // Windows may still be using the buffers above, so wait until it has let go of them.
        ::CancelIoEx(pipe.get(), nullptr);
        DWORD ignored = 0;
        if (reading) ::GetOverlappedResult(pipe.get(), &read, &ignored, TRUE);
        if (writing) ::GetOverlappedResult(pipe.get(), &write, &ignored, TRUE);
        ::DisconnectNamedPipe(pipe.get());
    }
};

PipeServer::PipeServer(PipeHandler& handler) : handler_(handler) {}

PipeServer::~PipeServer()
{
    ::SetEvent(stop_.get());
    if (thread_.joinable()) thread_.join();
}

UniqueHandle PipeServer::CreateInstance(bool first) const
{
    SECURITY_ATTRIBUTES attributes{.nLength = sizeof(SECURITY_ATTRIBUTES)};
    if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(kAccess, SDDL_REVISION_1,
                                                                &attributes.lpSecurityDescriptor, nullptr)) {
        return nullptr; // Never fall back to the much more open default access.
    }
    UniqueHandle pipe(::CreateNamedPipeW(
        name_.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, kMaxClients, kBufferSize,
        kBufferSize, 0, &attributes));
    const DWORD error = ::GetLastError();
    ::LocalFree(attributes.lpSecurityDescriptor);
    ::SetLastError(error);
    return pipe;
}

bool PipeServer::Start(const std::wstring& name, std::string& error)
{
    name_ = name;
    listener_ = CreateInstance(/*first*/ true);
    if (!IsValid(listener_)) {
        const DWORD code = ::GetLastError();
        error = code == ERROR_ACCESS_DENIED || code == ERROR_PIPE_BUSY ? "TidalPCARGB is already running"
                                                                       : "Cannot create the pipe: " + Win32Message(code);
        return false;
    }
    thread_ = std::thread([this] { Run(); });
    return true;
}

void PipeServer::Send(uint32_t client, std::string message, bool droppable)
{
    {
        const std::scoped_lock lock(mutex_);
        outgoing_.push_back({.client = client, .except = 0, .droppable = droppable, .message = std::move(message)});
    }
    ::SetEvent(wake_.get());
}

void PipeServer::Broadcast(std::string message, uint32_t except)
{
    {
        const std::scoped_lock lock(mutex_);
        outgoing_.push_back({.client = 0, .except = except, .droppable = false, .message = std::move(message)});
    }
    ::SetEvent(wake_.get());
}

void PipeServer::Run()
{
    Listen();
    for (;;) {
        std::vector<HANDLE> handles{stop_.get(), wake_.get()};
        if (listening_) handles.push_back(connected_.get());
        for (const auto& client : clients_) {
            if (client->reading) handles.push_back(client->readDone.get());
            if (client->writing) handles.push_back(client->writeDone.get());
        }
        // If listening failed, try again a little later instead of staying deaf.
        const bool deaf = !listening_ && clients_.size() < kMaxClients;
        const DWORD wait = ::WaitForMultipleObjects(static_cast<DWORD>(handles.size()), handles.data(), FALSE,
                                                    deaf ? kListenRetryMs : INFINITE);
        if (wait == WAIT_OBJECT_0) break;
        if (wait == WAIT_FAILED) {
            LogError("The pipe server stopped: {}", Win32Message(::GetLastError()));
            break;
        }

        if (listening_ && IsSignaled(connected_.get())) Accept();
        // Before any client is let go: as long as one instance exists, nobody else can take the pipe's name.
        if (!listening_) Listen();
        Deliver();
        for (const auto& client : clients_) {
            if (client->writing && IsSignaled(client->writeDone.get())) FinishWrite(*client);
            if (client->reading && IsSignaled(client->readDone.get())) FinishRead(*client);
        }
        std::erase_if(clients_, [this](const std::unique_ptr<Client>& client) {
            if (client->gone) handler_.OnDisconnect(client->id);
            return client->gone;
        });
        if (!listening_) Listen();
    }

    if (listening_ && !connectedEarly_) {
        ::CancelIoEx(listener_.get(), &connect_);
        DWORD ignored = 0;
        ::GetOverlappedResult(listener_.get(), &connect_, &ignored, TRUE);
    }
    for (const auto& client : clients_) handler_.OnDisconnect(client->id);
    clients_.clear();
    listener_.reset();
}

void PipeServer::Listen()
{
    while (clients_.size() < kMaxClients) { // When full, this goes on after one of them leaves.
        if (!IsValid(listener_)) listener_ = CreateInstance(/*first*/ false);
        if (!IsValid(listener_)) {
            LogError("Cannot accept more clients: {}", Win32Message(::GetLastError()));
            return;
        }

        connect_ = {.hEvent = connected_.get()};
        ::ResetEvent(connected_.get());
        const DWORD error = ::ConnectNamedPipe(listener_.get(), &connect_) ? ERROR_SUCCESS : ::GetLastError();
        if (error == ERROR_NO_DATA) { // A client came and left before this call.
            ::DisconnectNamedPipe(listener_.get());
            continue;
        }
        if (error != ERROR_SUCCESS && error != ERROR_IO_PENDING && error != ERROR_PIPE_CONNECTED) {
            LogError("Cannot wait for clients: {}", Win32Message(error));
            listener_.reset();
            return;
        }
        connectedEarly_ = error == ERROR_PIPE_CONNECTED;
        if (connectedEarly_) ::SetEvent(connected_.get());
        listening_ = true;
        return;
    }
}

void PipeServer::Accept()
{
    listening_ = false;
    DWORD ignored = 0;
    if (!connectedEarly_ && !::GetOverlappedResult(listener_.get(), &connect_, &ignored, FALSE)) {
        ::DisconnectNamedPipe(listener_.get()); // It left again already.
        return;
    }
    auto client = std::make_unique<Client>();
    client->id = ++lastClientId_;
    client->pipe = std::move(listener_);
    BeginRead(*client);
    clients_.push_back(std::move(client));
}

void PipeServer::Deliver()
{
    std::vector<Outgoing> outgoing;
    {
        const std::scoped_lock lock(mutex_);
        outgoing.swap(outgoing_);
    }
    for (const Outgoing& item : outgoing) {
        for (const auto& client : clients_) {
            if (item.client != 0 ? client->id != item.client : client->id == item.except) continue;
            if (item.droppable && client->output.size() >= kMaxQueuedBeforeDropping) continue;
            Queue(*client, item.message);
        }
    }
}

void PipeServer::Queue(Client& client, std::string_view message)
{
    if (client.gone) return;
    const auto length = static_cast<uint32_t>(message.size());
    std::string packet(kLengthBytes + message.size(), '\0');
    std::memcpy(packet.data(), &length, kLengthBytes);
    std::ranges::copy(message, packet.begin() + kLengthBytes);

    client.outputBytes += packet.size();
    if (client.outputBytes > kMaxQueuedBytes) {
        LogWarning("Disconnecting client {}: it does not read its messages", client.id);
        client.gone = true;
        return;
    }
    client.output.push_back(std::move(packet));
    if (!client.writing) BeginWrite(client);
}

void PipeServer::BeginRead(Client& client)
{
    ::ResetEvent(client.readDone.get());
    client.read = {.hEvent = client.readDone.get()};
    // Even when the data is there at once, the event gets signaled, so there is only one path.
    if (::ReadFile(client.pipe.get(), client.chunk.data(), kBufferSize, nullptr, &client.read) ||
        ::GetLastError() == ERROR_IO_PENDING) {
        client.reading = true;
    } else {
        client.gone = true;
    }
}

void PipeServer::FinishRead(Client& client)
{
    client.reading = false;
    DWORD received = 0;
    if (client.gone || !::GetOverlappedResult(client.pipe.get(), &client.read, &received, FALSE) || received == 0) {
        client.gone = true;
        return;
    }
    client.input.append(client.chunk.data(), received);

    size_t used = 0;
    while (client.input.size() - used >= kLengthBytes) {
        uint32_t length = 0;
        std::memcpy(&length, client.input.data() + used, kLengthBytes);
        if (length == 0 || length > kMaxMessage) {
            LogWarning("Disconnecting client {}: it sent a message of {} bytes", client.id, length);
            client.gone = true;
            return;
        }
        if (client.input.size() - used < kLengthBytes + length) break;
        const std::string_view message(client.input.data() + used + kLengthBytes, length);
        Queue(client, handler_.OnMessage(client.id, message));
        used += kLengthBytes + length;
    }
    client.input.erase(0, used);
    if (!client.gone) BeginRead(client);
}

void PipeServer::BeginWrite(Client& client)
{
    const std::string& packet = client.output.front();
    ::ResetEvent(client.writeDone.get());
    client.write = {.hEvent = client.writeDone.get()};
    if (::WriteFile(client.pipe.get(), packet.data(), static_cast<DWORD>(packet.size()), nullptr, &client.write) ||
        ::GetLastError() == ERROR_IO_PENDING) {
        client.writing = true;
    } else {
        client.gone = true;
    }
}

void PipeServer::FinishWrite(Client& client)
{
    client.writing = false;
    DWORD sent = 0;
    if (!::GetOverlappedResult(client.pipe.get(), &client.write, &sent, FALSE) || sent != client.output.front().size()) {
        client.gone = true;
        return;
    }
    client.outputBytes -= client.output.front().size();
    client.output.pop_front();
    if (!client.gone && !client.output.empty()) BeginWrite(client);
}

} // namespace tidal
