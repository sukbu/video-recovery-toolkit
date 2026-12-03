#include "result_rows.hpp"
#include <iostream>

int main() {
    using namespace vrt;
    ResultRow small, large, unknown;
    small.cells[source_file] = L"A.mp4";
    small.cells[size] = L"2 MiB";
    small.cells[duration] = L"3 s";
    small.bytes = 2 * 1048576;
    small.seconds = 3;
    large.cells[source_file] = L"B.mp4";
    large.cells[size] = L"10 MiB";
    large.cells[duration] = L"12 s";
    large.bytes = 10 * 1048576;
    large.seconds = 12;
    unknown.cells[source_file] = L"C.mp4";
    unknown.cells[duration] = L"-";
    if (compare_result_rows(small, large, size, true) >= 0 ||
        compare_result_rows(small, large, size, false) <= 0 ||
        compare_result_rows(small, large, duration, true) >= 0 ||
        compare_result_rows(small, large, duration, false) <= 0 ||
        compare_result_rows(unknown, small, duration, true) <= 0 ||
        compare_result_rows(unknown, small, duration, false) <= 0 ||
        compare_result_rows(small, large, source_file, false) <= 0 ||
        compare_result_rows(small, large, diagnosis, true) >= 0) {
        std::cerr << "Unexpected sort order\n";
        return 1;
    }
}
