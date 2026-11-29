#include "lamps.h"
#include "local_clock.h"
#include <cassert>

int main() {
    for (int count = 1; count <= 32; ++count) {
        if (count > 1) {
            assert(Lamps::x(0, count) == Lamps::BankLeft);
            assert(Lamps::x(Lamps::columns(count) - 1, count) + Lamps::size(count) == Lamps::BankLeft + Lamps::BankWidth);
        }
        for (int i = 0; i < count; ++i) {
            assert(Lamps::x(i, count) >= Lamps::BankLeft);
            assert(Lamps::x(i, count) + Lamps::size(count) <= Lamps::BankLeft + Lamps::BankWidth);
            if (i % Lamps::columns(count) != 0) {
                assert(Lamps::x(i - 1, count) + Lamps::size(count) < Lamps::x(i, count));
            }
            const int y = Lamps::y(Lamps::probeY(i, count), count);
            assert(y > 167 && y + Lamps::size(count) <= 231);
        }
    }
    assert(Lamps::columns(11) == 6 && Lamps::columns(32) == 8);

    using namespace Lamps;
    assert(cpu(Red, 1, 1200) == Red && cpu(Yellow, 99, 600) == Yellow);
    assert(cpu(Gray, 0, 0) == Gray && cpu(Green, -1, 0) == Gray);
    assert(cpu(Green, 15, 1000) == Green);
    assert(cpu(Green, 0, 0) == Green && cpu(Green, 0, 3000) == Green);
    assert(cpu(Green, 16, 600) == Green && cpu(Green, 40, 1000) == Dim);
    assert(cpu(Green, 41, 600) == Dim && cpu(Green, 75, 0) == Green);
    assert(cpu(Green, 76, 0) == Yellow && cpu(Green, 90, 600) == Dim);
    assert(cpu(Green, 91, 0) == Red && cpu(Green, 100, 600) == Dim);
    assert(network(Green, 0, 0) == Dim && network(Green, -1, 0) == Gray);
    assert(network(Green, 124999, 600) == Green && network(Green, 125000, 600) == Dim);
    assert(probe(true, 0, 110, false) == Yellow && probe(true, 0, 110, true) == Green);
    assert(probe(true, 0.4, 50, false) == Yellow && probe(true, 100, 0, true) == Red);
    assert(probe(true, -1, 50, false) == Gray && probe(false, 100, 1000, false) == Gray);

    tm local{};
    constexpr time_t epoch = 1795881600; // 2026-11-28 16:00 UTC
    assert(!LocalClock::read(0, 480, local));
    assert(LocalClock::read(epoch, 480, local));
    assert(local.tm_mon == 10 && local.tm_mday == 29 && local.tm_hour == 0 && local.tm_min == 0);
    assert(LocalClock::read(epoch, -330, local) && local.tm_hour == 10 && local.tm_min == 30);
    assert(LocalClock::inNightWindow(1380, 1380, 420));
    assert(LocalClock::inNightWindow(0, 1380, 420));
    assert(LocalClock::inNightWindow(419, 1380, 420));
    assert(!LocalClock::inNightWindow(420, 1380, 420));
    assert(!LocalClock::inNightWindow(1379, 1380, 420));
    assert(LocalClock::inNightWindow(600, 480, 660));
    assert(!LocalClock::inNightWindow(660, 480, 660));
    assert(!LocalClock::inNightWindow(480, 480, 480));
}
