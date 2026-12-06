#pragma once
#include <stdint.h>

namespace Wol {
constexpr uint32_t OfflineMs = 30000;
constexpr uint32_t CountdownMs = 30000;
constexpr uint32_t ZeroMs = 110;
constexpr uint32_t WaitMs = 300000;
constexpr uint32_t ResendMs = 15000;

enum class Phase : uint8_t { Online, Checking, Countdown, Zero, Waiting, Failed };

class Policy {
public:
    Phase phase() const { return phase_; }
    uint32_t elapsed(uint32_t now) const { return now - since_; }

    bool sendDue(uint32_t now) const {
        return (phase_ == Phase::Zero && elapsed(now) >= ZeroMs)
            || (phase_ == Phase::Waiting && elapsed(now) < 2 * WaitMs
                && elapsed(now) / ResendMs != sentSlot_);
    }

    bool update(uint32_t now, bool online) {
        if (online) {
            phase_ = Phase::Online;
            return false;
        }
        switch (phase_) {
            case Phase::Online: enter(Phase::Checking, now); break;
            case Phase::Checking:
                if (elapsed(now) >= OfflineMs) enter(Phase::Countdown, now);
                break;
            case Phase::Countdown:
                if (elapsed(now) >= CountdownMs) enter(Phase::Zero, now);
                break;
            case Phase::Zero:
                if (sendDue(now)) {
                    enter(Phase::Waiting, now);
                    sentSlot_ = 0;
                    return true;
                }
                break;
            case Phase::Waiting:
                if (elapsed(now) >= 2 * WaitMs) enter(Phase::Failed, now);
                else if (sendDue(now)) {
                    sentSlot_ = elapsed(now) / ResendMs;
                    return true;
                }
                break;
            case Phase::Failed: break;
        }
        return false;
    }

    uint32_t remaining(const uint32_t now) const {
        if (phase_ == Phase::Countdown && elapsed(now) < CountdownMs) {
            return (CountdownMs - elapsed(now) + 999U) / 1000U;
        }
        if (phase_ == Phase::Waiting && elapsed(now) < 2 * WaitMs) {
            return (WaitMs - elapsed(now) % WaitMs + 999U) / 1000U;
        }
        return 0;
    }

private:
    void enter(Phase phase, uint32_t now) {
        phase_ = phase;
        since_ = now;
    }

    Phase phase_ = Phase::Online;
    uint32_t since_ = 0;
    uint8_t sentSlot_ = 0;
};
}  // namespace Wol
