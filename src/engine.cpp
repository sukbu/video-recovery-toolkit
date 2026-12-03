#include "engine.hpp"
#include "run_progress.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <ctime>
#include <string_view>
#include <cctype>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
namespace vrt {
static bool healthy(const Record& r){return r.status=="OK"||r.status=="PROBE_OK"||r.status=="SAMPLE_OK"||r.status=="PACKET_OK";}
static bool repairable(const Record& r){return r.status=="MOOV_MISSING"||r.status=="SUSPECT"||r.status=="UNREADABLE";}
int Result::exit_code()const{if(cancelled)return 130;if(!error.empty())return 1;for(auto& r:records)if(!healthy(r)&&r.repair!="VERIFIED")return 2;return 0;}
static bool mp4(const fs::path& p){static const std::set<std::string> ex={".mp4",".mov",".m4v",".3gp"};return ex.count(lower(utf8(p.extension())))!=0;}
static bool video_file(const fs::path& p){static const std::set<std::string> ex={".mp4",".mov",".m4v",".mkv",".avi",".webm",".wmv",".flv",".ts",".m2ts",".mts",".mpg",".mpeg",".3gp",".vob",".mxf",".asf",".ogv"};return ex.count(lower(utf8(p.extension())))!=0;}
static bool reparse(const fs::path& p){std::error_code ec;if(fs::is_symlink(fs::symlink_status(p,ec))||ec)return true;
#ifdef _WIN32
    auto a=GetFileAttributesW(p.c_str());return a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_REPARSE_POINT)!=0;
#else
    return false;
#endif
}
static bool within(const fs::path& a,const fs::path& b){auto ai=a.begin();for(auto bi=b.begin();bi!=b.end();++bi,++ai){if(ai==a.end())return false;
#ifdef _WIN32
        if(CompareStringOrdinal(ai->c_str(),-1,bi->c_str(),-1,TRUE)!=CSTR_EQUAL)return false;
#else
        if(*ai!=*bi)return false;
#endif
    }return true;}
static bool same(const fs::path& a,const fs::path& b){std::error_code ec;return fs::equivalent(a,b,ec)||(!ec&&a==b);}
static std::string trimmed(std::string s){auto a=s.find_first_not_of(" \r\n\t");if(a==std::string::npos)return {};return s.substr(a,s.find_last_not_of(" \r\n\t")-a+1);}
static std::string compact(std::string s){for(auto& c:s)if(c=='\n'||c=='\r'||c=='\t')c=' ';return s.substr(0,2400);}
static std::string json(const std::string& s){std::ostringstream out;out<<'"';for(unsigned char c:s){switch(c){case '"':out<<"\\\"";break;case '\\':out<<"\\\\";break;case '\n':out<<"\\n";break;case '\r':out<<"\\r";break;case '\t':out<<"\\t";break;default:if(c<32)out<<"\\u"<<std::hex<<std::setw(4)<<std::setfill('0')<<int(c)<<std::dec;else out<<char(c);}}out<<'"';return out.str();}
static std::string csv(std::string s){auto t=trimmed(s);if(!t.empty()&&std::string("=+-@").find(t[0])!=std::string::npos)s="'"+s;std::string o="\"";for(auto c:s){if(c=='"')o+='"';o+=c;}return o+'"';}
static double number(const std::string& s){try{auto v=std::stod(s);return std::isfinite(v)&&v>=0?v:-1;}catch(...){return -1;}}
static std::string decimal(double d){if(d<0||!std::isfinite(d))return "";std::ostringstream os;os<<std::fixed<<std::setprecision(3)<<d;return os.str();}
static std::string jsonnum(double d){auto s=decimal(d);return s.empty()?"null":s;}
static void check(std::atomic_bool& cancel){if(cancel.load())throw Cancelled{};}
struct Boxes{bool ftyp=false,mdat=false,moov=false;std::string list,error;};
static uint64_t be(const unsigned char* p,int n){uint64_t v=0;while(n--)v=(v<<8)|*p++;return v;}
static Boxes inspect(const fs::path& p,uint64_t size,std::atomic_bool& cancel){Boxes b;std::ifstream in(p,std::ios::binary);if(!in){b.error="Cannot read file";return b;}uint64_t offset=0;std::set<std::string> seen;for(unsigned i=0;offset<size&&i<20000;++i){check(cancel);if(size-offset<8){b.error="Incomplete box header";break;}unsigned char buf[16]{};in.seekg(static_cast<std::streamoff>(offset));in.read(reinterpret_cast<char*>(buf),8);if(!in){b.error="Cannot read box header";break;}uint64_t len=be(buf,4),header=8;std::string type(reinterpret_cast<char*>(buf+4),4);if(!std::all_of(type.begin(),type.end(),[](unsigned char c){return c>=32&&c<=126;})){b.error="Unrecognized box type";break;}
        // Record recognizable headers even when the last mdat extends past EOF.
        if(seen.insert(type).second){if(!b.list.empty())b.list+=", ";b.list+=type;}b.ftyp|=type=="ftyp";b.mdat|=type=="mdat";b.moov|=type=="moov";
        if(len==1){in.read(reinterpret_cast<char*>(buf+8),8);if(!in){b.error="Incomplete extended-size header";break;}len=be(buf+8,8);header=16;}else if(!len)len=size-offset;if(type=="uuid")header+=16;if(len<header){b.error="Invalid "+type+" size";break;}if(len>size-offset){b.error=type+" extends past EOF";break;}offset+=len;
    }if(offset<size&&b.error.empty())b.error="Box inspection limit reached";return b;}
static bool tool_error(const std::string& s){auto e=lower(s);for(auto t:{"permission denied","access is denied","input/output error","i/o error","no such file or directory","no space left on device","not enough space","decoder not found","unknown decoder","unknown encoder","unrecognized option","option not found","protocol not on whitelist","error parsing options"})if(e.find(t)!=std::string::npos)return true;return false;}
static std::vector<fs::path> discover(const Options& o,std::atomic_bool& cancel,Strings& warnings){std::vector<fs::path> v;auto root=o.source;if(reparse(root))throw std::runtime_error("Source is a symbolic link or reparse point; choose its actual location.");if(fs::is_regular_file(root)){v.push_back(root);return v;}if(!fs::is_directory(root))throw std::runtime_error("Source not found: "+utf8(root));std::error_code ec;std::vector<fs::path> dirs{root};while(!dirs.empty()){check(cancel);auto dir=dirs.back();dirs.pop_back();fs::directory_iterator it(dir,fs::directory_options::skip_permission_denied,ec),end;if(ec){warnings.push_back(utf8(dir)+": "+ec.message());ec.clear();continue;}while(it!=end){check(cancel);auto p=it->path();auto name=lower(utf8(p.filename()));if(!reparse(p)&&!within(p,o.output)&&name!="$recycle.bin"&&name!="system volume information"&&name!="_videorecovery"){if(it->is_regular_file(ec)&&video_file(p))v.push_back(p);else if(o.recursive&&it->is_directory(ec))dirs.push_back(p);if(ec){warnings.push_back(utf8(p)+": "+ec.message());ec.clear();}}it.increment(ec);if(ec){warnings.push_back(utf8(dir)+": "+ec.message());ec.clear();break;}}}std::sort(v.begin(),v.end());return v;}
static std::string unquote(std::string v){v=trimmed(v);if(v.size()>=2&&v.front()=='"'&&v.back()=='"')v=v.substr(1,v.size()-2);return v;}
static void parse_probe(const std::string& s,Record& r){std::istringstream in(s);std::string line;std::map<int,std::map<std::string,std::string>> streams;double d=-1;while(std::getline(in,line)){auto eq=line.find('=');if(eq==std::string::npos)continue;auto k=line.substr(0,eq),v=unquote(line.substr(eq+1));if(k=="format.duration"){r.duration=number(v);continue;}auto pref=std::string("streams.stream.");if(k.compare(0,pref.size(),pref))continue;auto end=k.find('.',pref.size());if(end==std::string::npos)continue;try{streams[std::stoi(k.substr(pref.size(),end-pref.size()))][k.substr(end+1)]=v;}catch(...){}}
    for(auto& pair:streams){auto& m=pair.second;if(m["codec_type"]=="video"&&m["disposition.attached_pic"]!="1"){++r.videos;if(!r.video.empty())r.video+="; ";r.video+=m["codec_name"]+" "+m["width"]+"x"+m["height"]+" "+m["avg_frame_rate"]+" fps";d=std::max(d,number(m["duration"]));}else if(m["codec_type"]=="audio"){++r.audios;d=std::max(d,number(m["duration"]));}}if(r.duration<0)r.duration=d;
}
static std::pair<long long,double> progress(const std::string& s){std::istringstream in(s);std::string l;long long frames=0;double secs=-1;while(std::getline(in,l)){if(l.compare(0,6,"frame=")==0){try{frames=std::max(frames,std::stoll(l.substr(6)));}catch(...){}}else if(l.compare(0,12,"out_time_us=")==0){auto n=number(l.substr(12));if(n>=0)secs=std::max(secs,n/1000000);}}return {frames,secs};}
static bool early(double expected,double actual){return expected>0&&actual>=0&&expected-actual>std::max(.5,std::min(5.0,expected*.01));}
struct HardwareDecoder { std::string device, pixel_format; };
struct DecodeResult {
    long long frames = 0;
    std::string errors, tool_failure;
};

static void add_encoder_device(Strings& args, const std::string& encoder) {
    if (encoder == "h264_qsv")
        args.insert(args.end(), {"-init_hw_device", "qsv=vrt:hw", "-filter_hw_device", "vrt"});
}

static void add_video_encoder(Strings& args, const std::string& encoder) {
    args.insert(args.end(), {"-c:v", encoder});
    if (encoder == "h264_nvenc")
        args.insert(args.end(), {"-preset", "p4", "-rc", "vbr", "-cq", "20", "-b:v", "0", "-pix_fmt", "yuv420p"});
    else if (encoder == "h264_qsv")
        args.insert(args.end(), {"-vf", "format=nv12,hwupload=extra_hw_frames=32", "-global_quality", "22"});
    else if (encoder == "h264_amf")
        args.insert(args.end(), {"-rc", "cqp", "-qp_i", "20", "-qp_p", "22", "-pix_fmt", "yuv420p"});
    else
        args.insert(args.end(), {"-preset", "fast", "-crf", "20", "-pix_fmt", "yuv420p"});
}

class Engine {
    Options o;fs::path session,ffmpeg,ffprobe,untrunc;std::atomic_bool& cancel;Callback cb;std::atomic_uint seq{0};std::mutex cb_lock;
    fs::path source_root;
    std::size_t last_scan_count = 0;
    std::once_flag decoder_probe, encoder_probe;
    std::vector<HardwareDecoder> hardware_decoders;
    Strings hardware_encoders;

    const std::vector<HardwareDecoder>& decoders() {
        std::call_once(decoder_probe, [&] {
            const auto capabilities = child(ffmpeg, {"-hide_banner", "-hwaccels"}, "gpu_decoders", 12);
            if (capabilities.code != 0 || capabilities.timed_out) return;
            std::istringstream lines(capabilities.out);
            std::set<std::string> advertised;
            for (std::string line; std::getline(lines, line);) advertised.insert(trimmed(line));
            const HardwareDecoder candidates[] = {{"cuda", "cuda"},
#ifdef _WIN32
                {"d3d11va", "d3d11"},
#elif defined(__linux__)
                {"vaapi", "vaapi"},
#endif
            };
            for (const auto& candidate : candidates) {
                if (!advertised.count(candidate.device)) continue;
                // FFmpeg can advertise a backend even when its driver or device is missing.
                const auto probe = child(ffmpeg, {"-hide_banner", "-nostdin", "-v", "error",
                    "-init_hw_device", candidate.device, "-f", "lavfi", "-i", "color=s=128x128:r=1",
                    "-frames:v", "1", "-f", "null", "-"}, "gpu_device_" + candidate.device, 12);
                if (probe.code == 0 && !probe.timed_out && trimmed(probe.err).empty())
                    hardware_decoders.push_back(candidate);
            }
        });
        return hardware_decoders;
    }

    const Strings& encoders() {
        std::call_once(encoder_probe, [&] {
            const auto listing = child(ffmpeg, {"-hide_banner", "-encoders"}, "gpu_encoders", 12);
            if (listing.code != 0 || listing.timed_out) return;
            std::istringstream lines(listing.out);
            std::set<std::string> advertised;
            for (std::string line; std::getline(lines, line);) {
                std::istringstream row(line);
                std::string flags, name;
                if (row >> flags >> name && flags.size() == 6 && flags.front() == 'V')
                    advertised.insert(name);
            }
            for (const auto* encoder : {"h264_nvenc",
#ifdef _WIN32
                "h264_qsv", "h264_amf",
#endif
            }) {
                if (!advertised.count(encoder)) continue;
                Strings args = {"-hide_banner", "-nostdin", "-v", "error"};
                add_encoder_device(args, encoder);
                args.insert(args.end(), {"-f", "lavfi", "-i", "color=s=128x128:r=1", "-frames:v", "1",
                                         "-abort_on", "empty_output_stream"});
                add_video_encoder(args, encoder);
                args.insert(args.end(), {"-f", "null", "-"});
                const auto probe = child(ffmpeg, args, std::string("gpu_encoder_") + encoder, 12);
                if (probe.code == 0 && !probe.timed_out && trimmed(probe.err).empty())
                    hardware_encoders.emplace_back(encoder);
            }
        });
        return hardware_encoders;
    }

    DecodeResult decode(const Record& record, const std::string& mode, const std::string& stage,
                        const std::vector<double>& offsets, const HardwareDecoder* hardware = nullptr) {
        DecodeResult result;
        const bool sample = mode == "sample";
        for (auto offset : offsets) {
            check(cancel);
            Strings args = {"-hide_banner", "-nostdin", "-v", "error", "-nostats", "-progress", "pipe:1",
                            "-protocol_whitelist", "file,pipe"};
            if (sample) args.insert(args.end(), {"-ss", decimal(offset)});
            if (hardware) args.insert(args.end(), {"-hwaccel", hardware->device, "-hwaccel_output_format",
                                                  hardware->pixel_format, "-noautorotate"});
            args.insert(args.end(), {"-i", utf8(record.path), "-map", "0:V", "-map", "0:a?"});
            if (sample) args.insert(args.end(), {"-t", "2"});
            if (mode == "packet") args.insert(args.end(), {"-c", "copy"});
            else args.insert(args.end(), {"-fps_mode", "passthrough", "-abort_on", "empty_output_stream"});
            // Require hardware frames so an implicit software decode cannot count as GPU use.
            if (hardware) args.insert(args.end(), {"-c:v", "wrapped_avframe", "-pix_fmt", "+" + hardware->pixel_format});
            args.insert(args.end(), {"-f", "null", "-"});
            auto label = stage.empty() ? "Scan (" + mode + "): " + utf8(record.path.filename()) : stage;
            if (mode != "packet") label += hardware ? " [GPU " + hardware->device + "]" : " [CPU]";
            if (sample) label += " [window " + std::to_string(static_cast<int>(offset)) + "s]";
            const auto tag = hardware ? mode + "_gpu_" + hardware->device : mode;
            auto run = child(ffmpeg, args, tag, sample ? 120 : 0, sample ? 2 : record.duration, label);
            if (run.timed_out || tool_error(run.err)) {
                result.tool_failure = compact(run.timed_out ? "Scan timed out" : run.err);
                return result;
            }
            const auto decoded = progress(run.out);
            result.frames += decoded.first;
            if (run.code || !trimmed(run.err).empty() || !decoded.first || (!sample && early(record.duration, decoded.second))) {
                result.errors += " | " + (run.err.empty() ? "Nonzero exit, no frames or early end" : compact(run.err));
                if (hardware) return result;
            }
        }
        return result;
    }

    DecodeResult decode_with_fallback(Record& record, const std::string& mode, const std::string& stage,
                                      const std::vector<double>& offsets) {
        if (mode == "packet") return decode(record, mode, stage, offsets);
        if (o.gpu) {
            for (const auto& hardware : decoders()) {
                auto attempt = decode(record, mode, stage, offsets, &hardware);
                if (attempt.tool_failure.empty() && attempt.errors.empty()) {
                    record.scan_decoder = hardware.device;
                    return attempt;
                }
                emit(Event{"detail", "GPU decode unsuccessful (" + hardware.device + "): " +
                                     utf8(record.path.filename()) + " — retrying", 0, 0, {}, session});
            }
        }
        record.scan_decoder = "cpu";
        return decode(record, mode, stage, offsets);
    }

    void publish_recovery(Record& record) {
        if (record.recovered.empty()) return;
        try {
            const auto source_dir = record.path.parent_path();
            const auto relative_dir = source_dir.lexically_relative(source_root);
            if (relative_dir.empty() || !within(source_dir, source_root))
                throw std::runtime_error("Cannot determine the original folder");
            const auto destination = session / "recovered" / relative_dir;
            fs::create_directories(destination);

            auto name = record.path.filename();
            const auto extension = record.recovered.extension();
            const bool converted = lower(utf8(name.extension())) != lower(utf8(extension));
            if (converted) name.replace_extension(extension);

            auto target = destination / name;
            // Leave source names and directory names available for other results in this run.
            for (std::size_t suffix = 2; fs::exists(fs::symlink_status(target)) ||
                 (converted && fs::exists(fs::symlink_status(source_dir / target.filename()))); ++suffix) {
                auto alternate = name.stem();
                alternate += " (" + std::to_string(suffix) + ")";
                alternate += name.extension();
                target = destination / alternate;
            }
            target = target.lexically_normal();
            fs::rename(record.recovered, target);
            record.recovered = target;
        } catch (const std::exception& e) {
            record.note += " | Could not save the candidate under its original name; see its recorded path. ";
            record.note += e.what();
        }
    }

public:
    Engine(Options op,fs::path s,std::atomic_bool& c,Callback callback):o(std::move(op)),session(std::move(s)),cancel(c),cb(std::move(callback)){
        source_root = fs::is_directory(o.source) ? o.source : o.source.parent_path();
        ffmpeg=find_tool("ffmpeg",o.ffdir);ffprobe=find_tool("ffprobe",o.ffdir);if(ffmpeg.empty()||ffprobe.empty())throw std::runtime_error("FFmpeg and FFprobe are required. Install them or specify their folder.");
        if(!o.untrunc.empty()){untrunc=fs::is_directory(o.untrunc)?find_tool("untrunc",o.untrunc):fs::absolute(o.untrunc);if(untrunc.empty()||!fs::is_regular_file(untrunc))throw std::runtime_error("Untrunc executable not found");}else untrunc=find_tool("untrunc");fs::create_directories(session/"logs");
    }
    void emit(Event e) {
        if (!cb) return;
        std::lock_guard<std::mutex> lock(cb_lock);
        if (e.phase == "record") e.done = last_scan_count = std::max(last_scan_count, e.done);
        cb(std::move(e));
    }

    ChildResult child(const fs::path& exe, const Strings& args, const std::string& tag,
                      int timeout = 0, double dur = -1, std::string stage = {}) {
        auto log = session / "logs" / (std::to_string(++seq) + "_" + tag + ".txt");
        if (!stage.empty()) emit(Event{"detail", stage, 0, 0, {}, session});
        const auto started = RunClock::now();
        const auto& label = stage.empty() ? tag : stage;
        return run_child(exe, args, log, cancel, timeout, dur > 0 ? [&](const std::string& output) {
            const auto media_seconds = progress(output).second;
            if (media_seconds < 0) return;
            const auto percentage = static_cast<int>(100 * std::min(1.0, media_seconds / dur));
            const auto elapsed = std::chrono::duration<double>(RunClock::now() - started).count();
            const double eta = elapsed >= 2 ? estimate_remaining(elapsed, media_seconds, dur) : -1;
            emit(Event{"detail", label + ": " + std::to_string(percentage) + "%", 0, 0, {}, session, eta});
        } : Notify{});
    }
    Record diagnose(const fs::path& p,const std::string& mode,const std::string& stage={}){Record r;r.path=p;check(cancel);try{r.bytes=fs::file_size(p);if(!r.bytes){r.status="EMPTY";r.note="Zero bytes; no media payload to recover";return r;}Boxes b;if(mp4(p)){b=inspect(p,r.bytes,cancel);r.boxes=b.list+(b.error.empty()?"":" | "+b.error);
            // Only skip ffprobe if recognized MP4 payload, no moov, and a clean scan or EOF-truncated mdat.
            if(b.ftyp&&b.mdat&&!b.moov&&(b.error.empty()||b.error=="mdat extends past EOF")){r.status="MOOV_MISSING";r.note="Native top-level MP4 check: mdat present, moov not found; reference recovery required";return r;}}
        auto pr=child(ffprobe,{"-v","error","-protocol_whitelist","file,pipe","-show_entries","stream=codec_type,codec_name,width,height,avg_frame_rate,duration:stream_disposition=attached_pic:format=duration","-of","flat",utf8(p)},"probe",120);
        parse_probe(pr.out,r);if(pr.timed_out||tool_error(pr.err)){r.note=compact(pr.timed_out?"FFprobe timed out":pr.err);return r;}if(pr.code||!r.videos){r.status=(b.mdat&&(!b.moov||lower(pr.err).find("moov atom not found")!=std::string::npos))?"MOOV_MISSING":"UNREADABLE";r.note=compact(pr.err.empty()?"No readable video stream":pr.err);return r;}
        std::string issues=trimmed(pr.err);if(!b.error.empty())issues+=" | "+b.error;if(mode=="quick"){r.status=issues.empty()?"PROBE_OK":"SUSPECT";r.note=issues.empty()?"Metadata/structure checks passed; no full decoding":compact(issues);return r;}
        std::vector<double> offsets{0};if(mode=="sample"&&r.duration>4){offsets.push_back(std::max(0.0,r.duration/2-1));offsets.push_back(std::max(0.0,r.duration-3));std::sort(offsets.begin(),offsets.end());offsets.erase(std::unique(offsets.begin(),offsets.end()),offsets.end());}
        const auto decoded = decode_with_fallback(r, mode, stage, offsets);
        r.frames = decoded.frames;
        if (!decoded.tool_failure.empty()) { r.note = decoded.tool_failure; return r; }
        issues += decoded.errors;
        r.status=issues.empty()?(mode=="sample"?"SAMPLE_OK":mode=="packet"?"PACKET_OK":"OK"):"SUSPECT";r.note=issues.empty()?(mode=="sample"?"Start/middle/end sampled; gaps not checked":mode=="packet"?"Compressed packets read; no full decoding":"Mapped video/audio decoded without detected errors"):compact(issues);
        }catch(const Cancelled&){throw;}catch(const std::exception& e){r.status="CHECK_FAILED";r.note=e.what();}return r;}
    void recover(Record& r, const std::vector<Record>& pool) {
        check(cancel);
        if ((!repairable(r) && !o.force_repair) || r.status == "EMPTY" || r.status == "CHECK_FAILED") {
            r.repair = "SKIPPED";
            return;
        }
        const auto dest = session / "attempts" / std::to_string(++seq);
        fs::create_directories(dest);
        try {
            attempt_recovery(r, pool, dest);
        } catch (...) {
            publish_recovery(r);
            throw;
        }
        publish_recovery(r);
    }

private:
    void attempt_recovery(Record& r, const std::vector<Record>& pool, const fs::path& dest) {
        auto try_output=[&](const fs::path& exe,Strings args,const std::string& method,const fs::path& target, bool gpu_encode = false) {
            check(cancel);
            ChildResult rc;
            std::error_code ec;
            try {
                rc = child(exe, args, method, 0, r.duration, "Repair (" + method + "): " + utf8(r.path.filename()));
            } catch (const Cancelled&) {
                fs::remove(target, ec);
                throw;
            }
            if (gpu_encode && (rc.code != 0 || rc.timed_out)) {
                fs::remove(target, ec);
                return false;
            }
            if (!fs::is_regular_file(target, ec) || !fs::file_size(target, ec) || ec) return false;
            const auto stage = "Validate recovery (" + o.validation + "): " + utf8(r.path.filename());
            emit(Event{"detail", stage + " / " + method, 0, 0, {}, session});
            const auto val = diagnose(target, o.validation, stage);
            if (!val.videos || !val.frames) return false;
            const bool passed=val.status==(o.validation=="deep"?"OK":"SAMPLE_OK");
            const bool comparable=rc.code==0&&r.status!="MOOV_MISSING"&&r.duration>0&&val.duration>0&&r.videos>0&&std::abs(r.duration-val.duration)<=std::max(.25,std::min(2.0,r.duration*.005))&&val.videos>=r.videos&&val.audios>=r.audios;
            std::string q=passed?(comparable?(o.validation=="deep"?"VERIFIED":"SAMPLE_VALIDATED"):"UNCERTAIN"):"UNVERIFIED";
            auto rank=[](const std::string& x){return x=="VERIFIED"?4:x=="SAMPLE_VALIDATED"?3:x=="UNCERTAIN"?2:x=="UNVERIFIED"?1:0;};if(rank(q)>rank(r.repair)||(rank(q)==rank(r.repair)&&val.duration>r.recovered_duration)){r.repair=q;r.method=method;r.recovered=target;r.recovered_duration=val.duration;r.validation=o.validation;r.validation_status=val.status;r.validation_decoder=val.scan_decoder;}
            // Never call reference recovery complete: source length/track layout may be unknown.
            return q=="VERIFIED"||q=="SAMPLE_VALIDATED"||(r.status=="MOOV_MISSING"&&q=="UNCERTAIN"&&rc.code==0&&fs::file_size(target,ec)>=r.bytes*.9&&lower(rc.err+rc.out).find("premature end")==std::string::npos);};
        if(r.status=="MOOV_MISSING"){
            if(untrunc.empty()){r.repair="UNTRUNC_REQUIRED";r.note+=" | Install Untrunc or select its executable";return;}
            std::vector<fs::path> refs;if(!o.reference.empty()&&!same(o.reference,r.path)){auto ref=diagnose(o.reference,"quick");if(healthy(ref))refs.push_back(ref.path);}else if(o.auto_reference){std::vector<Record> candidates;for(auto& c:pool)if(healthy(c)&&c.videos&&c.path.parent_path()==r.path.parent_path()&&lower(utf8(c.path.extension()))==lower(utf8(r.path.extension()))&&!same(c.path,r.path))candidates.push_back(c);
                // A single-file repair also examines nearby siblings as reference candidates.
                if(candidates.empty()){std::vector<fs::path> siblings;std::error_code ec;for(fs::directory_iterator it(r.path.parent_path(),fs::directory_options::skip_permission_denied,ec),end;it!=end&&!ec;it.increment(ec)){check(cancel);auto p=it->path();if(!reparse(p)&&it->is_regular_file(ec)&&lower(utf8(p.extension()))==lower(utf8(r.path.extension()))&&!same(p,r.path))siblings.push_back(p);}auto dist=[&](const fs::path& p){std::error_code e1,e2;auto a=fs::last_write_time(p,e1),b=fs::last_write_time(r.path,e2);return e1||e2?1e30:std::abs(std::chrono::duration<double>(a-b).count());};std::sort(siblings.begin(),siblings.end(),[&](auto& a,auto& b){return dist(a)<dist(b);});for(auto& p:siblings){auto c=diagnose(p,"quick");if(healthy(c)&&c.videos)candidates.push_back(c);if(candidates.size()>=3)break;}}
                auto dist=[&](const fs::path& p){std::error_code e1,e2;auto a=fs::last_write_time(p,e1),b=fs::last_write_time(r.path,e2);return e1||e2?1e30:std::abs(std::chrono::duration<double>(a-b).count());};std::sort(candidates.begin(),candidates.end(),[&](const Record& a,const Record& b){return dist(a.path)<dist(b.path);});for(auto& c:candidates){refs.push_back(c.path);if(refs.size()>=3)break;}}
            if(refs.empty()){r.repair="REFERENCE_REQUIRED";r.note+=" | Select a healthy recording made with matching encoder settings";return;}
            for(std::size_t i=0;i<refs.size();++i)for(bool skip:{false,true}){auto method="untrunc_ref"+std::to_string(i+1)+(skip?"_skip":"");auto target=dest/(method+".mp4");Strings args={"-n"};if(skip)args.push_back("-s");args.insert(args.end(),{"-dst",utf8(target),utf8(refs[i]),utf8(r.path)});if(try_output(untrunc,args,method,target))return;}
        }else{
            auto transfer = [&](const std::string& method, const std::string& encoder = "") {
                const bool mkv = method == "remux_mkv";
                const auto ext = mkv ? ".mkv" : method == "remux_mov" ? ".mov" : ".mp4";
                const auto target = dest / (method + ext);
                Strings args = {"-hide_banner", "-nostdin", "-n", "-v", "error", "-nostats", "-progress", "pipe:1"};
                add_encoder_device(args, encoder);
                args.insert(args.end(), {"-protocol_whitelist", "file,pipe", "-fflags", "+genpts+discardcorrupt",
                    "-err_detect", "ignore_err", "-i", utf8(r.path), "-map", "0:V", "-map", "0:a?",
                    "-fps_mode", "passthrough"});
                if (encoder.empty()) args.insert(args.end(), {"-c", "copy"});
                else {
                    add_video_encoder(args, encoder);
                    args.insert(args.end(), {"-c:a", "aac"});
                }
                if (!mkv) args.insert(args.end(), {"-movflags", "+faststart"});
                args.insert(args.end(), {"-avoid_negative_ts", "make_zero", utf8(target)});
                return try_output(ffmpeg, args, method, target, !encoder.empty() && encoder != "libx264");
            };
            Strings remux_methods = {"remux_mp4", "remux_mkv"};
            const auto source_extension = lower(utf8(r.path.extension()));
            if (source_extension == ".mkv") std::reverse(remux_methods.begin(), remux_methods.end());
            if (source_extension == ".mov") remux_methods.insert(remux_methods.begin(), "remux_mov");
            for (const auto& method : remux_methods) {
                if (transfer(method)) return;
            }
            if (o.reencode) {
                if (o.gpu) {
                    for (const auto& encoder : encoders()) {
                        if (transfer("salvage_" + encoder, encoder)) return;
                    }
                }
                if (transfer("salvage_h264", "libx264")) return;
            }
        }if(r.repair.empty())r.repair="FAILED";
    }
};
static void reports(Result& result, const Options& options, const Strings& warnings, RunClock::time_point started) {
    const auto& base = result.session;
    if (base.empty()) return;
    std::ofstream txt(base / "report.txt", std::ios::binary), csvf(base / "report.csv", std::ios::binary),
                  js(base / "report.json", std::ios::binary);
    if (!txt || !csvf || !js) throw std::runtime_error("Cannot write reports");
    const auto* gpu = options.gpu ? "auto" : "off";
    txt << "\xef\xbb\xbfVideo Recovery Toolkit " << version << "\nOriginals are not modified. Completeness is not guaranteed."
        << "\nMode: " << options.mode << "\nRecovery validation: " << options.validation << "\nGPU preference: " << gpu
        << "\nState: " << (result.cancelled ? "cancelled" : result.error.empty() ? "complete" : "failed")
        << "\n" << result.error << '\n';
    csvf << "\xef\xbb\xbfpath,status,size_bytes,duration_s,video,repair,method,recovered_path,recovered_duration_s,"
            "note,boxes,validation,validation_status,scan_decoder,validation_decoder\r\n";
    js << "{\"version\":" << json(version) << ",\"mode\":" << json(options.mode)
       << ",\"validation\":" << json(options.validation) << ",\"gpu\":" << json(gpu)
       << ",\"cancelled\":" << (result.cancelled ? "true" : "false")
       << ",\"error\":" << json(result.error) << ",\"warnings\":[";
    for (size_t i = 0; i < warnings.size(); ++i) {
        if (i) js << ',';
        js << json(warnings[i]);
        txt << "Discovery warning: " << warnings[i] << '\n';
    }
    js << "],\"files\":[\n";
    bool first = true;
    for (const auto& r : result.records) {
        if (r.path.empty()) continue;
        const auto p = utf8(r.path);
        const auto recovered = utf8(r.recovered);
        txt << '\n' << p << '\n' << r.status << " | bytes=" << r.bytes << " | duration=" << decimal(r.duration)
            << " | " << r.video << '\n' << r.boxes << '\n' << r.note
            << "\nRepair: " << r.repair << " / " << r.method << " / " << recovered
            << "\nValidation: " << r.validation << " / " << r.validation_status << '\n';
        if (!r.scan_decoder.empty()) txt << "Scan decoder: " << r.scan_decoder << '\n';
        if (!r.validation_decoder.empty()) txt << "Validation decoder: " << r.validation_decoder << '\n';
        csvf << csv(p) << ',' << csv(r.status) << ',' << r.bytes << ',' << decimal(r.duration)
             << ',' << csv(r.video) << ',' << csv(r.repair) << ',' << csv(r.method) << ',' << csv(recovered)
             << ',' << decimal(r.recovered_duration) << ',' << csv(r.note) << ',' << csv(r.boxes)
             << ',' << csv(r.validation) << ',' << csv(r.validation_status)
             << ',' << csv(r.scan_decoder) << ',' << csv(r.validation_decoder) << "\r\n";
        if (!first) js << ",\n";
        first = false;
        js << "{\"path\":" << json(p) << ",\"status\":" << json(r.status) << ",\"size_bytes\":" << r.bytes
           << ",\"duration_s\":" << jsonnum(r.duration) << ",\"video\":" << json(r.video)
           << ",\"video_count\":" << r.videos << ",\"audio_count\":" << r.audios << ",\"frames\":" << r.frames
           << ",\"repair_status\":" << json(r.repair) << ",\"method\":" << json(r.method)
           << ",\"recovered_path\":" << json(recovered) << ",\"recovered_duration_s\":" << jsonnum(r.recovered_duration)
           << ",\"note\":" << json(r.note) << ",\"boxes\":" << json(r.boxes) << ",\"validation\":" << json(r.validation)
           << ",\"validation_status\":" << json(r.validation_status) << ",\"scan_decoder\":" << json(r.scan_decoder)
           << ",\"validation_decoder\":" << json(r.validation_decoder) << '}';
    }
    txt.flush();
    csvf.flush();
    js.flush();
    result.elapsed_ms = run_elapsed_ms(started);
    txt << "\nTotal time: " << format_run_time(result.elapsed_ms) << " (" << result.elapsed_ms << " ms)\n";
    js << "\n],\"elapsed_ms\":" << result.elapsed_ms << "}\n";
    if (!txt || !csvf || !js) throw std::runtime_error("Report write failed");
}

static bool read_csv_row(std::istream& input, Strings& row) {
    using Traits = std::char_traits<char>;
    if (input.peek() == Traits::eof()) return false;
    row.clear();
    for (;;) {
        std::string field;
        if (input.peek() == '"') {
            input.get();
            for (;;) {
                int c = input.get();
                if (c == Traits::eof()) throw std::runtime_error("Unterminated quoted field in report.csv");
                if (c == '"') {
                    if (input.peek() != '"') break;
                    input.get();
                }
                field += static_cast<char>(c);
            }
        } else {
            for (int c = input.peek(); c != Traits::eof() && c != ',' && c != '\r' && c != '\n'; c = input.peek()) {
                field += static_cast<char>(input.get());
            }
        }
        row.push_back(std::move(field));
        int delimiter = input.get();
        if (delimiter == ',') continue;
        if (delimiter == '\r' && input.peek() == '\n') input.get();
        if (delimiter == '\r' || delimiter == '\n' || delimiter == Traits::eof()) return true;
        throw std::runtime_error("Invalid field delimiter in report.csv");
    }
}

int export_named_recoveries(const fs::path& folder, std::ostream& out) {
    const auto run = fs::canonical(folder);
    if (!fs::is_directory(run)) throw std::runtime_error("Select a run folder containing report.csv");
    std::ifstream report(run / "report.csv", std::ios::binary);
    if (!report) throw std::runtime_error("Cannot open report.csv in the selected run folder");
    char bom[3]{};
    if (!report.read(bom, 3) || std::string(bom, 3) != "\xef\xbb\xbf") {
        report.clear();
        report.seekg(0);
    }
    Strings row;
    if (!read_csv_row(report, row)) throw std::runtime_error("Empty report.csv");
    const auto column = [&](const std::string& label) {
        const auto it = std::find(row.begin(), row.end(), label);
        if (it == row.end()) throw std::runtime_error("Missing report.csv column: " + label);
        return static_cast<std::size_t>(it - row.begin());
    };
    const auto original_col = column("path"), candidate_col = column("recovered_path"), status_col = column("repair");
    const auto columns = row.size();
    struct Copy { fs::path original, candidate; std::string status; bool converted; };
    std::vector<Copy> copies;
    while (read_csv_row(report, row)) {
        if (row.size() == 1 && row.front().empty()) continue;
        if (row.size() != columns) throw std::runtime_error("Wrong number of fields in report.csv row");
        if (row[candidate_col].empty()) continue;
        auto original = path8(row[original_col]);
        auto candidate = path8(row[candidate_col]);
        const bool converted = lower(utf8(original.extension())) != lower(utf8(candidate.extension()));
        copies.push_back({std::move(original), std::move(candidate), row[status_col], converted});
    }
    if (report.bad()) throw std::runtime_error("Read failed for report.csv");
    if (copies.empty()) { out << "No recovery candidates are listed in report.csv.\n"; return 0; }

    // Give exact names priority when a converted candidate has the same destination name.
    std::stable_partition(copies.begin(), copies.end(), [](const Copy& copy) { return !copy.converted; });
    const auto recovered = run / "recovered";
    auto destination = run / "recovered_named";
    for (std::size_t i = 2; ; ++i) {
        std::error_code ec;
        if (fs::create_directory(destination, ec)) break;
        if (ec && ec != std::errc::file_exists)
            throw fs::filesystem_error("Cannot create the export folder", destination, ec);
        destination = run / ("recovered_named (" + std::to_string(i) + ")");
    }
    std::ofstream log(destination / "Export_Report.txt", std::ios::binary);
    if (!log) throw std::runtime_error("Cannot create Export_Report.txt");
    log << "\xef\xbb\xbf";

    std::size_t copied = 0;
    const auto temporary = destination / "partial-copy.tmp";
    for (const auto& copy : copies) {
        try {
            const auto candidate = copy.candidate.lexically_normal();
            if (!candidate.is_absolute() || !within(candidate, recovered) || !video_file(candidate))
                throw std::runtime_error("Candidate is outside the selected recovery folder or has an unsupported extension");
            for (auto entry = candidate; ; entry = entry.parent_path()) {
                if (reparse(entry)) throw std::runtime_error("Candidate is missing or its path contains a link");
                if (within(recovered, entry)) break;
            }
            if (!fs::is_regular_file(candidate) || fs::file_size(candidate) == 0)
                throw std::runtime_error("Candidate is not a nonempty file");
            auto name = copy.original.filename();
            if (name.empty() || name == "." || name == "..") throw std::runtime_error("Invalid source filename");
            if (copy.converted) name.replace_extension(candidate.extension());
            auto target = destination / name;
            for (std::size_t i = 2; fs::exists(fs::symlink_status(target)); ++i) {
                auto alternate = name.stem();
                alternate += " (" + std::to_string(i) + ")";
                alternate += name.extension();
                target = destination / alternate;
            }
            fs::copy_file(candidate, temporary);
            fs::rename(temporary, target);
            log << "COPIED [" << copy.status << "] " << utf8(copy.original) << " -> " << utf8(target) << '\n';
            ++copied;
        } catch (const std::exception& e) {
            std::error_code ec;
            fs::remove(temporary, ec);
            log << "SKIPPED " << utf8(copy.original) << " | " << e.what() << '\n';
            if (ec) throw std::runtime_error("Could not remove incomplete copy: " + utf8(temporary));
        }
    }
    out << "Copied " << copied << " of " << copies.size() << " candidates to " << utf8(destination) << '\n';
    log.flush();
    if (!log) throw std::runtime_error("Could not finish Export_Report.txt");
    return copied == copies.size() ? 0 : 2;
}
static std::string source_label(const fs::path& path, bool directory) {
    const auto source = directory && !path.has_filename() ? path.parent_path() : path;
    auto label = utf8(directory ? source.filename() : source.stem());
    if (label.empty()) {
        const auto root = utf8(path.root_name());
        label = root.size() == 2 && root[1] == ':' ? std::string("Drive-") + root[0] : "Root";
    }
    for (char& c : label) {
        if (static_cast<unsigned char>(c) < 32 || std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos)
            c = '_';
    }
    constexpr std::size_t max_label_bytes = 56;
    if (label.size() > max_label_bytes) {
        auto end = max_label_bytes;
        while ((static_cast<unsigned char>(label[end]) & 0xc0) == 0x80) --end;
        label.resize(end);
    }
    const auto last = label.find_last_not_of(" .");
    if (last == std::string::npos) return "Source";
    label.resize(last + 1);
    return label;
}

static fs::path create_run_folder(const Options& options, bool directory,
                                  std::chrono::system_clock::time_point wall_started) {
    const auto stamp = std::chrono::system_clock::to_time_t(wall_started);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &stamp) != 0) throw std::runtime_error("Cannot read the local start time");
#else
    if (!localtime_r(&stamp, &local)) throw std::runtime_error("Cannot read the local start time");
#endif
    std::ostringstream timestamp;
    timestamp << std::put_time(&local, "%Y-%m-%d_%H-%M-%S");
    const auto prefix = "run_" + timestamp.str() + "_" + source_label(options.source, directory) +
                        "_" + options.mode + (options.repair ? "-repair" : "-scan");
    auto name = prefix;
    for (std::size_t suffix = 2; ; ++suffix) {
        auto path = options.output / path8(name);
        std::error_code ec;
        if (fs::create_directory(path, ec)) return path;
        if (ec && ec != std::errc::file_exists)
            throw fs::filesystem_error("Cannot create the run folder", path, ec);
        name = prefix + "_" + std::to_string(suffix);
    }
}

Result execute(Options options, std::atomic_bool& cancel, Callback callback) {
    const auto started = RunClock::now();
    const auto wall_started = std::chrono::system_clock::now();
    Result result;
    Strings warnings;
    const auto remove_unscanned = [&] {
        result.records.erase(std::remove_if(result.records.begin(), result.records.end(),
                                           [](const Record& r) { return r.path.empty(); }),
                             result.records.end());
    };
    try {
        if (options.source.empty()) throw std::runtime_error("Choose a source path");
        if (options.mode != "quick" && options.mode != "sample" && options.mode != "packet" && options.mode != "deep")
            throw std::runtime_error("Invalid scan mode");
        if (options.validation != "sample" && options.validation != "deep")
            throw std::runtime_error("Validation must be sample or deep");
        options.source = fs::absolute(options.source).lexically_normal();
        if (reparse(options.source)) throw std::runtime_error("Source is missing or a reparse point");
        options.source = fs::canonical(options.source);
        const bool directory = fs::is_directory(options.source);
        if (options.output.empty())
            options.output = (directory ? options.source : options.source.parent_path()) / "_VideoRecovery";
        options.output = fs::weakly_canonical(fs::absolute(options.output));
        if (directory && within(options.source, options.output))
            throw std::runtime_error("Output must not equal or contain the source folder");
        if (!options.reference.empty()) options.reference = fs::canonical(options.reference);
        if (options.jobs < 1 || options.jobs > 8) throw std::runtime_error("Jobs must be 1 to 8");
        fs::create_directories(options.output);
        result.session = create_run_folder(options, directory, wall_started);
        Engine engine(options, result.session, cancel, callback);
        engine.emit(Event{"session", utf8(result.session), 0, 0, {}, result.session});
        const auto paths = discover(options, cancel, warnings);
        if (paths.empty()) warnings.push_back("No video files found in selected scope");
        engine.emit(Event{"scan_start", "Scanning " + std::to_string(paths.size()) + " file(s)...",
                          0, paths.size(), {}, result.session});
        result.records.resize(paths.size());
        std::atomic_size_t next{0}, done{0};
        std::atomic_bool worker_failed{false};
        std::mutex error_lock;
        std::string worker_error;
        std::vector<std::thread> workers;
        const auto worker = [&] {
            try {
                while (!cancel.load() && !worker_failed.load()) {
                    const auto index = next++;
                    if (index >= paths.size()) break;
                    auto record = engine.diagnose(paths[index], options.mode);
                    result.records[index] = record;
                    const auto completed = ++done;
                    engine.emit(Event{"record", utf8(record.path), completed, paths.size(), std::move(record), result.session});
                }
            } catch (const Cancelled&) {
            } catch (const std::exception& e) {
                std::lock_guard<std::mutex> lock(error_lock);
                worker_error = e.what();
                worker_failed = true;
            }
        };
        try {
            for (std::size_t i = 0; i < std::min<std::size_t>(options.jobs, paths.size()); ++i)
                workers.emplace_back(worker);
        } catch (...) {
            cancel = true;
            for (auto& thread : workers) thread.join();
            throw;
        }
        for (auto& thread : workers) thread.join();
        if (worker_failed) throw std::runtime_error(worker_error);
        remove_unscanned();
        check(cancel);
        if (options.repair) {
            const auto needs_repair = [&](const Record& record) { return repairable(record) || options.force_repair; };
            const auto total = static_cast<std::size_t>(std::count_if(result.records.begin(), result.records.end(), needs_repair));
            engine.emit(Event{"phase", "Scan complete. Repair queue: " + std::to_string(total) +
                              " file(s); validation: " + options.validation, 0, total, {}, result.session});
            std::size_t completed = 0;
            for (auto& record : result.records) {
                check(cancel);
                if (!needs_repair(record)) continue;
                auto active = record;
                active.repair = "IN_PROGRESS";
                engine.emit(Event{"repair_start", utf8(record.path), completed, total, std::move(active), result.session});
                try {
                    engine.recover(record, result.records);
                } catch (const Cancelled&) {
                    record.repair = "CANCELLED";
                    throw;
                } catch (const std::exception& e) {
                    record.repair = "FAILED";
                    record.note += " | " + std::string(e.what());
                }
                engine.emit(Event{"repair", utf8(record.path), ++completed, total, record, result.session});
            }
        }
    } catch (const Cancelled&) {
        result.cancelled = true;
    } catch (const std::exception& e) {
        result.error = e.what();
    }
    remove_unscanned();
    if (cancel.load()) result.cancelled = true;
    if (callback && !result.session.empty())
        callback(Event{"finishing", "Saving reports...", 0, 0, {}, result.session});
    result.elapsed_ms = run_elapsed_ms(started);
    try {
        reports(result, options, warnings, started);
    } catch (const std::exception& e) {
        result.elapsed_ms = run_elapsed_ms(started);
        result.error += " | " + std::string(e.what());
    }
    if (callback)
        callback(Event{"finished", result.error, 0, result.records.size(), {}, result.session, -1, result.elapsed_ms});
    return result;
}
}
