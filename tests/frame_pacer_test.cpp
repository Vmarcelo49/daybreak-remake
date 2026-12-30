// The world has to move the same distance on every refresh, however the driver spaces the loop.
#include "app/frame_pacer.h"
#include "battle/fixed_step.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { ++failures; std::printf("FAIL: %s\n", what); }
}

// Largest error of one refresh's movement, as a fraction of the even step, with a fighter at
// constant speed drawn the way the match draws it: previous tick, current tick, alpha.
double worstJump(const std::vector<double>& pattern, double period, bool paced) {
    gameplay::FixedStep clock;
    FramePacer pacer;
    double tick = 0.0, shown = 0.0, worst = 0.0;
    for (int frame = 0; frame < 1200; ++frame) {
        const double raw = pattern[frame % pattern.size()];
        tick += clock.advance(paced ? pacer.smooth(raw) : raw);
        const double drawn = tick - 1.0 + clock.alpha();
        if (frame > 20)
            worst = std::max(worst, std::abs((drawn - shown) * gameplay::FixedStep::seconds / period - 1.0));
        shown = drawn;
    }
    return worst;
}
}  // namespace

int main() {
    const double period = 1.0 / 75.0;
    const std::vector<double> even{period};
    const std::vector<double> burst{0.002, 2 * period - 0.002};
    const std::vector<double> triple{0.001, 0.001, 3 * period - 0.002};
    std::printf("worst jump at 75 Hz, raw -> paced: even %.2f -> %.2f, pairs %.2f -> %.2f, triples %.2f -> %.2f\n",
                worstJump(even, period, false), worstJump(even, period, true),
                worstJump(burst, period, false), worstJump(burst, period, true),
                worstJump(triple, period, false), worstJump(triple, period, true));
    check(worstJump(burst, period, false) > 0.5, "raw bursts make the world jump");
    check(worstJump(even, period, true) < 0.01, "even frames stay even");
    check(worstJump(burst, period, true) < 0.01, "pairs are evened out");
    check(worstJump(triple, period, true) < 0.3, "triples are mostly evened out");

    // No time is lost or made up when the rate changes: 180 Hz, then 60 Hz.
    FramePacer pacer;
    double in = 0.0, out = 0.0;
    for (int i = 0; i < 400; ++i) {
        const double raw = i < 200 ? 1.0 / 180.0 : 1.0 / 60.0;
        in += raw;
        out += pacer.smooth(raw);
        check(std::abs(in - out) < 0.045, "the paced clock stays near real time");
    }
    check(std::abs(in - out) < 0.045, "the total time is kept");
    check(pacer.smooth(0.4) == 0.4, "a stall passes through whole");
    check(std::abs(pacer.smooth(1.0 / 60.0) - 1.0 / 60.0) < 1e-9, "a stall leaves the average alone");

    // The limiter holds the rate whatever a frame costs, and does not rush after a late one.
    FrameLimiter limiter;
    double clock = 100.0;
    for (int i = 0; i < 101; ++i) {
        if (i == 1) in = clock;
        clock += i % 2 ? 0.001 : 0.006;
        clock += limiter.wait(clock, 100);
    }
    check(std::abs(clock - in - 1.0) < 0.012, "100 frames at 100 FPS take a second");
    clock += 0.5;
    check(limiter.wait(clock, 100) == 0.0, "a late frame does not wait");
    check(limiter.wait(clock, 100) > 0.009, "and the next one waits a full period");
    check(limiter.wait(clock, 0) == 0.0, "no limit does not wait");

    FrameSpread spread;
    for (int i = 0; i < 100; ++i) spread.add(burst[i % 2]);
    check(spread.percentile(0.05) < 3.0 && spread.percentile(0.95) > 24.0, "the spread shows bursts");
    std::printf("frame_pacer_test: %s\n", failures ? "failed" : "ok");
    return failures ? 1 : 0;
}
