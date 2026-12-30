#pragma once
#include <algorithm>
#include <array>
#include <cstddef>

// Vsync shows frames at an even rate, but the driver may release the loop in bursts: 2 ms, then
// 24 ms, on a 75 Hz display. The average is right, and so is the FPS counter, yet a world advanced
// by those raw deltas jumps by a different distance on every refresh. The mean of the last frames
// is what the display really shows, and it hands out the same total time.
class FramePacer
{
  public:
    // A stall is real lost time, so it passes through whole and leaves the average alone.
    static constexpr double stallSeconds = 0.05;

    double smooth(double delta)
    {
        if (delta <= 0.0 || delta >= stallSeconds)
            return delta;
        if (!primed_)
        {
            recent_.fill(delta);
            primed_ = true;
        }
        recent_[next_] = delta;
        next_          = (next_ + 1) % recent_.size();
        double sum     = 0.0;
        for (const double value : recent_)
            sum += value;
        return sum / static_cast<double>(recent_.size());
    }

  private:
    std::array<double, 8> recent_{};
    std::size_t           next_   = 0;
    bool                  primed_ = false;
};

// The frame limit. Each frame is due one period after the last one was due, not after it ended, so
// the rate holds whatever a frame costs; a late frame starts over instead of being caught up.
class FrameLimiter
{
  public:
    // Seconds to wait before the next frame. 0 frames per second is no limit.
    double wait(double now, int framesPerSecond)
    {
        if (framesPerSecond <= 0)
        {
            due_ = 0.0;
            return 0.0;
        }
        due_ = std::max(due_ + 1.0 / framesPerSecond, now);
        return due_ - now;
    }

  private:
    double due_ = 0.0;
};

// Milliseconds between frames, in 0.5 ms steps. An average cannot tell even frames from bursts.
class FrameSpread
{
  public:
    void add(double delta)
    {
        const double bucket = std::clamp(delta * 2000.0, 0.0, static_cast<double>(counts_.size() - 1));
        ++counts_[static_cast<std::size_t>(bucket)];
        ++total_;
    }
    double percentile(double fraction) const
    {
        const double wanted = fraction * static_cast<double>(total_);
        double       seen   = 0.0;
        for (std::size_t i = 0; i < counts_.size(); ++i)
        {
            seen += counts_[i];
            if (seen >= wanted)
                return static_cast<double>(i) * 0.5;
        }
        return static_cast<double>(counts_.size() - 1) * 0.5;
    }

  private:
    std::array<unsigned, 200> counts_{};
    unsigned long long        total_ = 0;
};
