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
            assert(y > 167 && y + Lamps::size(count) <= 235);
        }
    }
    assert(Lamps::columns(11) == 6 && Lamps::columns(32) == 8);

    using namespace Lamps;
    assert(beat(0) == 0 && beat(124) == 0 && beat(125) == 1);
    assert(beat(249) == 1 && beat(250) == 2 && beat(375) == 3);
    assert(beat(499) == 3 && beat(500) == 0 && beat(625) == 1);
    // 掉线（Red）显示灰色：离线只代表没有数据，不是告警。
    assert(cpu(Red, 1, 2) == Gray && cpu(Yellow, 99, 1) == Yellow);
    assert(cpu(Gray, 0, 0) == Gray && cpu(Green, -1, 0) == Gray);
    assert(cpu(Green, 15, 3) == Green && cpu(Green, 0, 2) == Green);
    assert(cpu(Green, 16, 1) == Green && cpu(Green, 40, 2) == Dim);
    assert(cpu(Green, 41, 1) == Dim && cpu(Green, 75, 0) == Green);
    assert(cpu(Green, 76, 0) == Yellow && cpu(Green, 90, 1) == Dim);
    assert(cpu(Green, 91, 0) == Red && cpu(Green, 100, 1) == Dim);
    for (uint8_t phase = 0; phase < 4; ++phase) {
        assert(network(Green, 0, phase) == Dim && network(Green, -1, phase) == Gray);
        assert(network(Green, 1, phase) == Green && network(Green, 500000, phase) == Green);
        assert(network(Green, 500001, phase) == cpu(Green, 41, phase));
        assert(network(Green, 500001, phase) == network(Green, 900000, phase));
    }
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
