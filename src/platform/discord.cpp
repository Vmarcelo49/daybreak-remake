#include "platform/discord.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#endif

namespace plat {
namespace {

using namespace std::chrono_literals;

constexpr const char* kApplication = "1587904684356542527";      // the game's id on Discord: public, not a secret
constexpr int kPipes = 10;             // Discord takes the first free one of these
constexpr auto kRetry = 15s;           // between two looks for a Discord that is not there
constexpr auto kPace = 4s;             // Discord takes five updates in twenty seconds
constexpr auto kLook = 500ms;          // how often what it says is read
constexpr uint32_t kLongest = 64 * 1024;

enum Op : uint32_t { kHello = 0, kFrame = 1, kClose = 2, kPing = 3, kPong = 4 };

// The local pipe. Reading never waits.
class Pipe {
public:
    ~Pipe() { close(); }
    bool open();
    void close();
    bool write(const char* data, size_t size);
    bool read(std::vector<char>& into);          // adds what has come; false when the other end is gone

private:
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int handle_ = -1;
#endif
};

#ifdef _WIN32

bool Pipe::open() {
    for (int i = 0; i < kPipes; ++i) {
        const std::string name = "\\\\.\\pipe\\discord-ipc-" + std::to_string(i);
        handle_ = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (handle_ != INVALID_HANDLE_VALUE) return true;
    }
    return false;
}

void Pipe::close() {
    if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
    handle_ = INVALID_HANDLE_VALUE;
}

bool Pipe::write(const char* data, size_t size) {
    DWORD done = 0;
    return WriteFile(handle_, data, static_cast<DWORD>(size), &done, nullptr) && done == size;
}

bool Pipe::read(std::vector<char>& into) {
    DWORD waiting = 0;
    if (!PeekNamedPipe(handle_, nullptr, 0, nullptr, &waiting, nullptr)) return false;
    if (!waiting) return true;
    const size_t before = into.size();
    into.resize(before + waiting);
    DWORD got = 0;
    const bool ok = ReadFile(handle_, into.data() + before, waiting, &got, nullptr);
    into.resize(before + got);
    return ok;
}

#else

#ifdef MSG_NOSIGNAL
constexpr int kQuietly = MSG_NOSIGNAL;           // a Discord that closes must not end the game
#else
constexpr int kQuietly = 0;
#endif

bool Pipe::open() {
    std::string folder = "/tmp";
    for (const char* name : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"})
        if (const char* const value = std::getenv(name); value && *value) {
            folder = value;
            break;
        }
    // As a plain program, from Flatpak and from Snap.
    for (const char* inside : {"/", "/app/com.discordapp.Discord/", "/snap.discord/"})
        for (int i = 0; i < kPipes; ++i) {
            sockaddr_un at = {};
            at.sun_family = AF_UNIX;
            const std::string path = folder + inside + "discord-ipc-" + std::to_string(i);
            if (path.size() >= sizeof at.sun_path) continue;
            std::memcpy(at.sun_path, path.c_str(), path.size() + 1);
            handle_ = socket(AF_UNIX, SOCK_STREAM, 0);
            if (handle_ < 0) return false;
            // A Discord that hangs may keep this thread for a second, and the end of the game with it, but no longer.
            const timeval most = {1, 0};
            setsockopt(handle_, SOL_SOCKET, SO_SNDTIMEO, &most, sizeof most);
#ifdef SO_NOSIGPIPE
            const int on = 1;
            setsockopt(handle_, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
#endif
            if (connect(handle_, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0) return true;
            close();
        }
    return false;
}

void Pipe::close() {
    if (handle_ >= 0) ::close(handle_);
    handle_ = -1;
}

bool Pipe::write(const char* data, size_t size) {
    while (size > 0) {
        const ssize_t done = send(handle_, data, size, kQuietly);
        if (done <= 0) return false;
        data += done, size -= static_cast<size_t>(done);
    }
    return true;
}

bool Pipe::read(std::vector<char>& into) {
    std::array<char, 4096> some;
    for (;;) {
        const ssize_t got = recv(handle_, some.data(), some.size(), MSG_DONTWAIT);
        if (got > 0) into.insert(into.end(), some.begin(), some.begin() + got);
        else return got < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR);
    }
}

#endif

// Each message is its kind and its length, both little-endian like every machine this runs on, and then JSON.
bool send(Pipe& pipe, Op op, const std::string& json) {
    const uint32_t head[2] = {op, static_cast<uint32_t>(json.size())};
    std::string all(reinterpret_cast<const char*>(head), sizeof head);
    all += json;
    return pipe.write(all.data(), all.size());
}

std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) >= 0x20) out += c;
    }
    return out + '"';
}

long long processId() {
#ifdef _WIN32
    return static_cast<long long>(GetCurrentProcessId());
#else
    return getpid();
#endif
}

// Answers what has come whole. False when Discord says goodbye or makes no sense.
bool answer(Pipe& pipe, std::vector<char>& come, bool& welcomed) {
    uint32_t head[2];
    while (come.size() >= sizeof head) {
        std::memcpy(head, come.data(), sizeof head);
        if (head[1] > kLongest) return false;
        if (come.size() < sizeof head + head[1]) return true;
        const std::string body(come.data() + sizeof head, head[1]);
        come.erase(come.begin(), come.begin() + static_cast<std::ptrdiff_t>(sizeof head + head[1]));
        if (head[0] == kClose) return false;
        if (head[0] == kPing && !send(pipe, kPong, body)) return false;
        if (head[0] == kFrame) welcomed = true;  // the first one is READY; nothing may be asked before it
    }
    return true;
}

}  // namespace

std::string activityMessage(const std::optional<Activity>& activity, long long process, unsigned nonce) {
    std::string shown = "null";
    if (activity) {
        shown = "{\"timestamps\":{\"start\":" + std::to_string(activity->since) + "}";
        if (!activity->what.empty()) shown += ",\"details\":" + quoted(activity->what);
        if (!activity->detail.empty()) shown += ",\"state\":" + quoted(activity->detail);
        shown += "}";
    }
    return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(process) + ",\"activity\":" + shown + "},\"nonce\":\"" +
           std::to_string(nonce) + "\"}";
}

Discord::Discord() : thread_([this] { run(); }) {}

Discord::~Discord() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    changed_.notify_one();
    thread_.join();
}

void Discord::show(const std::optional<Activity>& activity) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (wanted_ == activity) return;
        wanted_ = activity;
    }
    changed_.notify_one();
}

void Discord::run() {
    using Clock = std::chrono::steady_clock;
    std::unique_lock<std::mutex> lock(mutex_);
    const auto wait = [&](auto time) { changed_.wait_for(lock, time, [this] { return stop_; }); };
    unsigned nonce = 0;
    while (!stop_) {
        if (!wanted_) {                          // nothing to say: Discord is left alone
            changed_.wait(lock, [this] { return stop_ || wanted_.has_value(); });
            continue;
        }
        lock.unlock();
        Pipe pipe;                               // closing it takes the activity away by itself
        bool alive = pipe.open() && send(pipe, kHello, std::string("{\"v\":1,\"client_id\":\"") + kApplication + "\"}");
        bool welcomed = false;
        std::vector<char> come;
        std::optional<Activity> said;
        Clock::time_point last = Clock::now() - kPace;
        lock.lock();
        while (alive && !stop_) {
            const std::optional<Activity> wanted = wanted_;
            lock.unlock();
            alive = pipe.read(come) && answer(pipe, come, welcomed);
            if (alive && welcomed && !(wanted == said) && Clock::now() - last >= kPace) {
                alive = send(pipe, kFrame, activityMessage(wanted, processId(), ++nonce));
                said = wanted;
                last = Clock::now();
            }
            lock.lock();
            if (alive) wait(kLook);
        }
        if (!stop_) wait(kRetry);
    }
}

}  // namespace plat
