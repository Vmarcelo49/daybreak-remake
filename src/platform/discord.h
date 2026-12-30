#pragma once
// What the player is doing, on their Discord profile (Rich Presence). It talks to the Discord program of this
// computer through its local pipe, without a library, an account or the internet. Without Discord nothing happens.
// Adapted from Higurashi Nightbreak, the owner's own game.
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace plat {

struct Activity {
    std::string what, detail;   // two lines; an empty one is left out
    long long since = 0;        // Unix seconds, for the clock beside them
    bool operator==(const Activity& o) const { return what == o.what && detail == o.detail && since == o.since; }
};

// The message that sets it, or takes it away.
std::string activityMessage(const std::optional<Activity>&, long long process, unsigned nonce);

class Discord {
public:
    Discord();
    ~Discord();
    // Returns at once: a thread of its own finds Discord, waits for it and never sends faster than it allows.
    void show(const std::optional<Activity>&);

private:
    void run();

    std::mutex mutex_;
    std::condition_variable changed_;
    std::optional<Activity> wanted_;
    bool stop_ = false;
    std::thread thread_;        // last: everything it uses exists before it starts
};

}  // namespace plat
