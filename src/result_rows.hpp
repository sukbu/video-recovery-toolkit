#pragma once

#include "engine.hpp"
#include <array>

namespace vrt {
enum ResultColumn { source_file, diagnosis, size, duration, video, repair, details, recovered_path, column_count };

struct ResultRow {
    fs::path path;
    std::uintmax_t bytes = 0;
    double seconds = -1;
    std::array<std::wstring, column_count> cells;
};

inline int compare_result_rows(const ResultRow& left, const ResultRow& right, ResultColumn column,
                               bool ascending) noexcept {
    int order;
    if (column == size) {
        order = (left.bytes > right.bytes) - (left.bytes < right.bytes);
    } else if (column == duration) {
        const bool left_missing = left.seconds < 0;
        const bool right_missing = right.seconds < 0;
        if (left_missing != right_missing) return left_missing ? 1 : -1;
        order = (left.seconds > right.seconds) - (left.seconds < right.seconds);
    } else {
        order = left.cells[column].compare(right.cells[column]);
    }
    if (order == 0) return left.cells[source_file].compare(right.cells[source_file]);
    const int direction = ascending ? 1 : -1;
    return order < 0 ? -direction : direction;
}
}
