#include "run_progress.hpp"
#include <iostream>
#include <stdexcept>

int main() {
    using namespace vrt;
    using namespace std::chrono_literals;
    const RunClock::time_point start{};
    RunProgress timing(start);
    const auto expect = [&](RunClock::time_point now, const std::string& expected) {
        const auto actual = timing.display(now);
        if (actual.find(expected) == std::string::npos) {
            throw std::runtime_error("Expected '" + expected + "' in '" + actual + "'");
        }
    };
    try {
        expect(start + 1s, "Elapsed: 00:00:01  |  Remaining: Estimating");
        timing.update(Event{"scan_start", "", 0, 5, {}, {}}, start + 2s);
        timing.update(Event{"record", "", 2, 5, {}, {}}, start + 8s);
        expect(start + 9s, "Scan remaining: ~00:00:08");
        timing.update(Event{"record", "", 1, 5, {}, {}}, start + 9s);
        expect(start + 10s, "Scan remaining: ~00:00:07");
        expect(start + 18s, "Scan remaining: Estimating");

        timing.update(Event{"phase", "", 0, 2, {}, {}}, start + 20s);
        expect(start + 21s, "Repair remaining: Estimating");
        timing.update(Event{"detail", "", 0, 0, {}, {}, 18.0}, start + 25s);
        expect(start + 26s, "Current step: ~00:00:17");
        timing.update(Event{"repair", "", 1, 2, {}, {}}, start + 29s);
        expect(start + 30s, "Repair remaining: ~00:00:08");
        if (timing.display(start + 30s).find("Current step") != std::string::npos)
            throw std::runtime_error("Step estimate survived completion");
        timing.finalizing(start + 31s);
        expect(start + 32s, "Finalizing");
        timing.update(Event{"finished", "", 0, 0, {}, {}, -1, 3723000}, start + 33s);
        expect(start + 34s, "Total time: 01:02:03");
        if (estimate_remaining(5, 2, 10) != 20 || estimate_remaining(5, 0, 10) >= 0 ||
            estimate_remaining(5, 10, 10) >= 0)
            throw std::runtime_error("Invalid remaining-time estimate");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
