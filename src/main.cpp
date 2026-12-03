#include "engine.hpp"
#include "run_progress.hpp"
#include <iostream>
#include <csignal>
#include <stdexcept>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
static std::atomic_bool stop{false};
static void signal_handler(int){stop.store(true);}
int entry(const vrt::Strings& args){using namespace vrt;Options o;try{
        if (args.size() > 1 && args[1] == "--export-named") {
            if (args.size() != 3) throw std::runtime_error("Usage: vrt --export-named RUN_FOLDER");
            return export_named_recoveries(path8(args[2]), std::cout);
        }
        for(size_t i=1;i<args.size();++i){auto a=args[i];auto val=[&](){if(++i>=args.size())throw std::runtime_error("Missing value for "+a);return args[i];};if(a=="--help"||a=="-h"){std::cout<<"Video Recovery Toolkit "<<version<<" (C++17)\nUsage: vrt SOURCE [-o OUTPUT] [--mode quick|sample|packet|deep] [--recursive] [--repair] [--validation sample|deep] [--gpu auto|off] [--force-repair] [--jobs 1..8] [--ffmpeg-dir DIR] [--untrunc FILE] [--reference FILE] [--no-auto-reference] [--no-reencode]\n       vrt --export-named RUN_FOLDER\nDefault: quick scan, one worker, no repair. --repair performs all scans before repair. GPU acceleration defaults to auto; choose --gpu off for CPU processing.\nRecovery validation defaults to sample; choose --validation deep for full decoding. --force-repair also remuxes passing files; use on a selected file.\nExit: 0 passed, 1 execution error, 2 unresolved/uncertain, 130 cancelled.\n";return 0;}else if(a=="--version"){std::cout<<version<<'\n';return 0;}else if(a=="-o"||a=="--output")o.output=path8(val());else if(a=="--mode"||a=="--scan-mode")o.mode=val();else if(a=="--validation")o.validation=val();else if (a == "--gpu") {
                const auto mode = val();
                if (mode != "auto" && mode != "off") throw std::runtime_error("GPU mode must be auto or off");
                o.gpu = mode == "auto";
            }else if(a=="--quick")o.mode="quick";else if(a=="--recursive")o.recursive=true;else if(a=="--repair")o.repair=true;else if(a=="--force-repair"){o.force_repair=true;o.repair=true;}else if(a=="--jobs")o.jobs=static_cast<unsigned>(std::stoul(val()));else if(a=="--ffmpeg-dir")o.ffdir=path8(val());else if(a=="--untrunc")o.untrunc=path8(val());else if(a=="--reference")o.reference=path8(val());else if(a=="--no-auto-reference")o.auto_reference=false;else if(a=="--no-reencode")o.reencode=false;else if(!a.empty()&&a[0]=='-')throw std::runtime_error("Unknown option: "+a);else if(o.source.empty())o.source=path8(a);else throw std::runtime_error("Unexpected argument: "+a);}
        if(o.source.empty())throw std::runtime_error("Select a source. Run --help for options.");
        std::signal(SIGINT,signal_handler);auto r=execute(o,stop,[](Event e){if(e.phase=="record"||e.phase=="repair")std::cout<<'['<<e.done<<'/'<<e.total<<"] "<<e.record.status<<" / "<<e.record.repair<<" / "<<utf8(e.record.path)<<'\n';else if(e.phase=="session"||e.phase=="detail"||e.phase=="phase"||e.phase=="repair_start")std::cout<<e.message<<'\n';std::cout.flush();});if(!r.error.empty())std::cerr<<r.error<<'\n';if(!r.session.empty())std::cout<<"Reports: "<<utf8(r.session)<<'\n';
        std::cout << "Total time: " << format_run_time(r.elapsed_ms) << " (" << r.elapsed_ms << " ms)\n";
        return r.exit_code();}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
#ifdef _WIN32
int wmain(int argc,wchar_t** argv){SetConsoleOutputCP(CP_UTF8);vrt::Strings args;for(int i=0;i<argc;++i)args.push_back(vrt::utf8(vrt::fs::path(argv[i])));return entry(args);}
#else
int main(int argc,char** argv){return entry(vrt::Strings(argv,argv+argc));}
#endif
