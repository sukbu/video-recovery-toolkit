#include "engine.hpp"
#include <fstream>
#include <sstream>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <stdexcept>
#include <algorithm>
#include <cctype>
#include <system_error>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <cerrno>
extern char **environ;
#endif
namespace vrt {
std::string utf8(const fs::path& p){return p.u8string();}
fs::path path8(const std::string& s){return fs::u8path(s);}
std::string lower(std::string s){for(char& c:s)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return s;}
static bool regular(const fs::path& p){std::error_code e;return fs::is_regular_file(p,e);}
#ifdef _WIN32
static std::wstring wide(const std::string& s){return path8(s).wstring();}
static fs::path envpath(const wchar_t* n){DWORD size=GetEnvironmentVariableW(n,nullptr,0);if(!size)return {};std::wstring s(size,L'\0');DWORD got=GetEnvironmentVariableW(n,s.data(),size);if(!got||got>=size)return {};s.resize(got);return fs::path(s);}
#endif
fs::path find_tool(const std::string& name,const fs::path& dir){
#ifdef _WIN32
    auto file=path8(name+".exe");
#else
    auto file=path8(name);
#endif
    if(!dir.empty()){
        for(auto p:{dir/file,dir/"bin"/file})if(regular(p))return fs::absolute(p);
        return {};
    }
#ifdef _WIN32
    std::wstring module(32768,L'\0');DWORD len=GetModuleFileNameW(nullptr,module.data(),static_cast<DWORD>(module.size()));if(len&&len<module.size()){module.resize(len);auto base=fs::path(module).parent_path();for(auto p:{base/file,base/"bin"/file,base/"ffmpeg"/"bin"/file})if(regular(p))return p;}
    auto local=envpath(L"LOCALAPPDATA")/"VideoRecoveryToolkit"/"tools";
    for(auto p:{local/"untrunc"/file,local/"ffmpeg"/"bin"/file})if(regular(p))return fs::absolute(p);
    auto paths=envpath(L"PATH").native();std::wstringstream ss(paths);std::wstring part;
    while(std::getline(ss,part,L';')){if(part.size()>=2&&part.front()==L'"'&&part.back()==L'"')part=part.substr(1,part.size()-2);if(part.empty())continue;auto p=fs::path(part)/file;if(regular(p))return fs::absolute(p);}
#else
    auto e=std::getenv("PATH");std::stringstream ss(e?e:"");std::string part;while(std::getline(ss,part,':')){if(part.empty())continue;auto p=path8(part)/file;if(regular(p)&&access(p.c_str(),X_OK)==0)return fs::absolute(p);}
#endif
    return {};
}
static std::string read_limited(const fs::path& p,std::size_t limit,bool tail=false){std::ifstream in(p,std::ios::binary);if(!in)return {};if(tail){in.seekg(0,std::ios::end);auto n=in.tellg();if(n>static_cast<std::streamoff>(limit))in.seekg(-static_cast<std::streamoff>(limit),std::ios::end);else in.seekg(0);}std::string s(limit,'\0');in.read(s.data(),static_cast<std::streamsize>(limit));s.resize(static_cast<std::size_t>(in.gcount()));return s;}
#ifdef _WIN32
static std::wstring quote(const std::wstring& s){std::wstring q=L"\"";unsigned slashes=0;for(auto c:s){if(c==L'\\'){++slashes;continue;}if(c==L'"'){q.append(2*slashes+1,L'\\');q+=c;}else{q.append(slashes,L'\\');q+=c;}slashes=0;}q.append(2*slashes,L'\\');q+=L'"';return q;}
struct Handle{HANDLE h=INVALID_HANDLE_VALUE;explicit Handle(HANDLE x=INVALID_HANDLE_VALUE):h(x){}~Handle(){if(h&&h!=INVALID_HANDLE_VALUE)CloseHandle(h);}Handle(const Handle&)=delete;bool valid()const{return h&&h!=INVALID_HANDLE_VALUE;}};
#endif
ChildResult run_child(const fs::path& exe,const Strings& args,const fs::path& logfile,std::atomic_bool& cancel,int timeout_seconds,Notify progress){
    if(cancel.load())throw Cancelled{};
    auto stdout_path=logfile;stdout_path+=L".stdout";auto stderr_path=logfile;stderr_path+=L".stderr";
    ChildResult r;bool cancelled=false;
    auto started=std::chrono::steady_clock::now(), last=started;
    auto check=[&](){auto now=std::chrono::steady_clock::now();cancelled=cancel.load();r.timed_out=timeout_seconds>0&&now-started>std::chrono::seconds(timeout_seconds);if(progress&&now-last>std::chrono::seconds(1)){last=now;progress(read_limited(stdout_path,4096,true));}return cancelled||r.timed_out;};
    {
#ifdef _WIN32
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        Handle out(CreateFileW(stdout_path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        Handle err(CreateFileW(stderr_path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        Handle in(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!out.valid()||!err.valid()||!in.valid())throw std::runtime_error("Cannot open child process logs");
        // Restrict handle inheritance explicitly, so unrelated file handles are not inherited.
        SIZE_T bytes=0;InitializeProcThreadAttributeList(nullptr,1,0,&bytes);std::vector<unsigned char> storage(bytes);auto attrs=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(attrs,1,0,&bytes))throw std::runtime_error("Cannot initialize process attributes");
        struct AttrGuard{LPPROC_THREAD_ATTRIBUTE_LIST a;~AttrGuard(){DeleteProcThreadAttributeList(a);}} ag{attrs};
        HANDLE handles[]={in.h,out.h,err.h};if(!UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr))throw std::runtime_error("Cannot set process handle list");
        STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;si.StartupInfo.hStdInput=in.h;si.StartupInfo.hStdOutput=out.h;si.StartupInfo.hStdError=err.h;si.lpAttributeList=attrs;
        PROCESS_INFORMATION pi{};auto cmd=quote(exe.wstring());for(auto& a:args)cmd+=L" "+quote(wide(a));
        if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&si.StartupInfo,&pi))throw std::runtime_error("Cannot start "+utf8(exe)+" (Windows error "+std::to_string(GetLastError())+")");
        Handle process(pi.hProcess),thread(pi.hThread);
        try{while(true){auto w=WaitForSingleObject(process.h,50);if(w==WAIT_OBJECT_0)break;if(w==WAIT_FAILED)throw std::runtime_error("Process wait failed");if(check()){TerminateProcess(process.h,1);WaitForSingleObject(process.h,INFINITE);break;}}}catch(...){TerminateProcess(process.h,1);WaitForSingleObject(process.h,INFINITE);throw;}
        DWORD status=1;GetExitCodeProcess(process.h,&status);r.code=static_cast<int>(status);
#else
        posix_spawn_file_actions_t fa;int rc=posix_spawn_file_actions_init(&fa);if(rc)throw std::system_error(rc,std::generic_category(),"spawn init");
        struct Guard{posix_spawn_file_actions_t* a;~Guard(){posix_spawn_file_actions_destroy(a);}} g{&fa};
        auto act=[&](int d,const fs::path& p,int flags){int e=posix_spawn_file_actions_addopen(&fa,d,p.c_str(),flags,0600);if(e)throw std::system_error(e,std::generic_category(),"spawn log");};
        act(0,"/dev/null",O_RDONLY);act(1,stdout_path,O_WRONLY|O_CREAT|O_EXCL);act(2,stderr_path,O_WRONLY|O_CREAT|O_EXCL);
        Strings argv{utf8(exe)};argv.insert(argv.end(),args.begin(),args.end());std::vector<char*> av;for(auto& s:argv)av.push_back(s.data());av.push_back(nullptr);pid_t pid{};
        rc=posix_spawn(&pid,exe.c_str(),&fa,nullptr,av.data(),environ);if(rc)throw std::system_error(rc,std::generic_category(),"spawn "+utf8(exe));int status=0;
        auto stop=[&](){kill(pid,SIGKILL);while(waitpid(pid,&status,0)<0&&errno==EINTR){}};
        try{while(true){auto w=waitpid(pid,&status,WNOHANG);if(w==pid)break;if(w<0&&errno!=EINTR)throw std::runtime_error("waitpid failed");if(check()){stop();break;}std::this_thread::sleep_for(std::chrono::milliseconds(20));}}catch(...){stop();throw;}
        r.code=WIFEXITED(status)?WEXITSTATUS(status):128+(WIFSIGNALED(status)?WTERMSIG(status):0);
#endif
    }
    r.out=read_limited(stdout_path,1024*1024);r.err=read_limited(stderr_path,1024*1024);
    // Full stdout/stderr remain on disk; use the tail for FFmpeg's final progress.
    if(r.out.size()==1024*1024)r.out+=read_limited(stdout_path,65536,true);
    std::ofstream log(logfile,std::ios::binary);log<<"Executable: "<<utf8(exe)<<"\nArguments (one per line):\n";for(auto& a:args)log<<a<<'\n';log<<"Exit: "<<r.code<<"; timeout="<<r.timed_out<<"; cancelled="<<cancelled<<"\nSee adjacent .stdout and .stderr logs.\n";
    if(cancelled||cancel.load())throw Cancelled{};
    return r;
}
}
