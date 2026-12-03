#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <string>
#include <vector>
#include <cstdint>
namespace vrt {
namespace fs = std::filesystem;
inline constexpr auto version = "2.0.0-alpha.7";
using Strings = std::vector<std::string>;
using Notify = std::function<void(const std::string&)>;
struct Cancelled {};
struct Options {
    fs::path source, output, ffdir, untrunc, reference;
    std::string mode = "quick", validation = "sample";
    bool recursive = false, repair = false, auto_reference = true, reencode = true, force_repair = false;
    bool gpu = true;
    unsigned jobs = 1;
};
struct Record {
    fs::path path, recovered;
    std::uintmax_t bytes = 0;
    std::string status = "CHECK_FAILED", note, video, boxes, repair, method, validation, validation_status;
    std::string scan_decoder, validation_decoder;
    double duration = -1, recovered_duration = -1;
    int videos = 0, audios = 0;
    long long frames = 0;
};
struct Event {
    std::string phase, message;
    std::size_t done=0, total=0;
    Record record;
    fs::path session;
    double step_remaining = -1;
    std::int64_t elapsed_ms = -1;
};
using Callback = std::function<void(Event)>;
struct Result {
    fs::path session;
    std::vector<Record> records;
    bool cancelled=false;
    std::string error;
    std::int64_t elapsed_ms = 0;
    int exit_code() const;
};
struct ChildResult { int code=-1; bool timed_out=false; std::string out,err; };
std::string utf8(const fs::path& p);
fs::path path8(const std::string& s);
fs::path find_tool(const std::string& name, const fs::path& dir = {});
std::string lower(std::string s);
ChildResult run_child(const fs::path& exe, const Strings& args, const fs::path& logfile, std::atomic_bool& cancel, int timeout_seconds=0, Notify progress={});
Result execute(Options o, std::atomic_bool& cancel, Callback cb={});
int export_named_recoveries(const fs::path& folder, std::ostream& out);
}
