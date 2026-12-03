#pragma once

#include "engine.hpp"
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace vrt {
using RunClock = std::chrono::steady_clock;

inline std::int64_t run_elapsed_ms(RunClock::time_point start, RunClock::time_point now = RunClock::now()) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
}

inline std::string format_run_time(std::int64_t milliseconds) {
    const auto seconds = milliseconds / 1000;
    std::ostringstream time;
    time << std::setfill('0') << std::setw(2) << seconds / 3600 << ':'
         << std::setw(2) << (seconds / 60) % 60 << ':' << std::setw(2) << seconds % 60;
    return time.str();
}

inline double estimate_remaining(double elapsed, double completed, double total) {
    if (elapsed <= 0 || completed <= 0 || completed >= total) return -1;
    const auto estimate = elapsed * ((total - completed) / completed);
    return std::isfinite(estimate) && estimate > 0 ? estimate : -1;
}

class RunProgress {
    enum class Stage { discovery, scan, repair, finishing };
    Stage stage = Stage::discovery;
    RunClock::time_point started, stage_started, stage_measured, step_measured;
    std::size_t completed = 0, total = 0;
    double stage_estimate = -1, step_estimate = -1;
    std::int64_t final_elapsed = -1;

    void begin(Stage next, std::size_t count, RunClock::time_point now) {
        stage = next;
        stage_started = stage_measured = step_measured = now;
        total = count;
        completed = 0;
        stage_estimate = step_estimate = -1;
    }

    static std::string remaining_text(double seconds) {
        if (!std::isfinite(seconds) || seconds <= 0) return "Estimating...";
        if (seconds > 365 * 24 * 60 * 60) return "over 365 days";
        return "~" + format_run_time(static_cast<std::int64_t>(std::ceil(seconds)) * 1000);
    }

public:
    explicit RunProgress(RunClock::time_point now = RunClock::now()) : started(now) {
        begin(Stage::discovery, 0, now);
    }

    void finalizing(RunClock::time_point now = RunClock::now()) { begin(Stage::finishing, 0, now); }

    void update(const Event& event, RunClock::time_point now = RunClock::now()) {
        if (event.phase == "scan_start") begin(Stage::scan, event.total, now);
        else if (event.phase == "phase") begin(Stage::repair, event.total, now);
        else if (event.phase == "finishing") finalizing(now);
        else if (event.phase == "finished") final_elapsed = event.elapsed_ms;
        else if (event.phase == "repair_start") step_estimate = -1;
        else if (event.phase == "detail") {
            step_estimate = event.step_remaining;
            step_measured = now;
        } else if ((event.phase == "record" || event.phase == "repair") && event.done > completed) {
            completed = event.done;
            step_estimate = -1;
            const auto elapsed = std::chrono::duration<double>(now - stage_started).count();
            stage_estimate = estimate_remaining(elapsed, static_cast<double>(completed), static_cast<double>(total));
            stage_measured = now;
        }
    }

    std::string display(RunClock::time_point now = RunClock::now()) const {
        if (final_elapsed >= 0) {
            const auto duration = final_elapsed < 1000 ? std::to_string(final_elapsed) + " ms" : format_run_time(final_elapsed);
            return "Total time: " + duration;
        }
        auto text = "Elapsed: " + format_run_time(run_elapsed_ms(started, now));
        if (stage == Stage::finishing) return text + "  |  Finalizing...";
        const auto stage_left = stage_estimate - std::chrono::duration<double>(now - stage_measured).count();
        const auto step_left = step_estimate - std::chrono::duration<double>(now - step_measured).count();
        if (stage == Stage::discovery) return text + "  |  Remaining: Estimating...";
        text += stage == Stage::scan ? "  |  Scan remaining: " : "  |  Repair remaining: ";
        if (total > 0 && completed == total) return text + "00:00:00";
        text += remaining_text(stage_left);
        if (step_left > 0) text += "  |  Current step: " + remaining_text(step_left);
        return text;
    }
};
}
