// include/players/AgentSeatSystem.h: Win32 on Windows, POSIX elsewhere.
#include <players/AgentSeatSystem.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace AgentSeat::System {

namespace {
std::string randomToken() {
    std::random_device device;
    static const char digits[]="0123456789abcdef";
    std::string token;
    for(int i=0;i<32;++i) token+=digits[device()%16];
    return token;
}
}

#ifdef _WIN32
// ---- Windows ------------------------------------------------------------------------------------
// Narrow strings are UTF-8, as the game's own paths are (createDir, SDL_GetBasePath).

bool bringToFront(int pid) {
    struct Search { DWORD pid; HWND window; } search{DWORD(pid),nullptr};
    EnumWindows([](HWND window, LPARAM value) -> BOOL {
        Search& wanted=*reinterpret_cast<Search*>(value);
        DWORD owner=0;
        GetWindowThreadProcessId(window,&owner);
        if(owner!=wanted.pid || !IsWindowVisible(window)) return TRUE;
        wanted.window=window;
        return FALSE;
    },reinterpret_cast<LPARAM>(&search));
    if(!search.window) return false;
    DWORD active=0;
    GetWindowThreadProcessId(GetForegroundWindow(),&active);
    if(active==GetCurrentProcessId()) SetForegroundWindow(search.window);
    return true;
}

namespace {
std::wstring wide(const std::string& text) {
    if(text.empty()) return {};
    const int size=MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),nullptr,0);
    std::wstring result(size_t(size),L'\0');
    MultiByteToWideChar(CP_UTF8,0,text.data(),int(text.size()),result.data(),size);
    return result;
}
std::string lastError(const std::string& what) {
    const DWORD error=GetLastError();
    char* message=nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER|FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,error,0,
                   reinterpret_cast<char*>(&message),0,nullptr);
    std::string text=message ? message : "error "+std::to_string(error);
    if(message) LocalFree(message);
    while(!text.empty() && (text.back()=='\n' || text.back()=='\r' || text.back()=='.')) text.pop_back();
    return what+": "+text;
}
struct Handle {
    HANDLE value=nullptr;
    Handle()=default;
    explicit Handle(HANDLE h):value(h==INVALID_HANDLE_VALUE ? nullptr : h) {}
    Handle(Handle&& other) noexcept:value(std::exchange(other.value,nullptr)) {}
    Handle& operator=(Handle&& other) noexcept { if(this!=&other) { reset(); value=std::exchange(other.value,nullptr); } return *this; }
    ~Handle() { reset(); }
    void reset() { if(value) CloseHandle(value); value=nullptr; }
    HANDLE release() { return std::exchange(value,nullptr); }
};
// One argument as the C runtime's command-line parser reads it back.
void appendQuoted(std::wstring& line, const std::wstring& argument) {
    if(!line.empty()) line+=L' ';
    if(!argument.empty() && argument.find_first_of(L" \t\n\v\"")==std::wstring::npos) { line+=argument; return; }
    line+=L'"';
    for(auto it=argument.begin();;++it) {
        size_t slashes=0;
        while(it!=argument.end() && *it==L'\\') { ++it; ++slashes; }
        if(it==argument.end()) { line.append(slashes*2,L'\\'); break; }
        if(*it==L'"') line.append(slashes*2+1,L'\\');
        else line.append(slashes,L'\\');
        line+=*it;
    }
    line+=L'"';
}
bool sameName(const std::wstring& entry, const std::wstring& name) {
    const size_t equals=entry.find(L'=',1);
    if(equals!=name.size()) return false;
    return CompareStringOrdinal(entry.c_str(),int(equals),name.c_str(),int(name.size()),TRUE)==CSTR_EQUAL;
}
// The game's environment with the changes, as CreateProcessW's sorted UTF-16 block.
std::wstring environmentBlock(const Environment& changes) {
    std::vector<std::wstring> entries;
    if(wchar_t* block=GetEnvironmentStringsW()) {
        for(const wchar_t* entry=block;*entry;entry+=wcslen(entry)+1) entries.emplace_back(entry);
        FreeEnvironmentStringsW(block);
    }
    auto drop=[&](const std::wstring& name) {
        entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const std::wstring& e) { return sameName(e,name); }),entries.end());
    };
    for(const auto& [name,value]:changes.set) { drop(wide(name)); entries.push_back(wide(name)+L"="+wide(value)); }
    for(const auto& name:changes.remove) drop(wide(name));
    std::sort(entries.begin(),entries.end(),[](const std::wstring& a, const std::wstring& b) {
        return CompareStringOrdinal(a.c_str(),int(a.size()),b.c_str(),int(b.size()),TRUE)==CSTR_LESS_THAN;
    });
    std::wstring result;
    for(const auto& entry:entries) { result+=entry; result+=L'\0'; }
    result+=L'\0';
    return result;
}
}

Process::Process(Process&& other) noexcept
    :process(std::exchange(other.process,-1)),job(std::exchange(other.job,-1)),done(other.done),code(other.code),signal(other.signal) {
    for(int i=0;i<2;++i) outputs[i]=std::exchange(other.outputs[i],-1);
}
Process& Process::operator=(Process&& other) noexcept {
    if(this!=&other) {
        release();
        process=std::exchange(other.process,-1); job=std::exchange(other.job,-1);
        for(int i=0;i<2;++i) outputs[i]=std::exchange(other.outputs[i],-1);
        done=other.done; code=other.code; signal=other.signal;
    }
    return *this;
}
Process::~Process() { release(); }
void Process::release() {
    closeOutputs();
    for(auto* h:{&process,&job}) if(*h!=-1) { CloseHandle(reinterpret_cast<HANDLE>(*h)); *h=-1; }
}
void Process::closeOutputs() {
    for(auto& h:outputs) if(h!=-1) { CloseHandle(reinterpret_cast<HANDLE>(h)); h=-1; }
}

Process Process::start(const std::vector<std::string>& argv, const Environment& environment,
                       const std::string& directory, const std::string& input, const std::string& log) {
    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
    Handle stdinRead, stdoutWrite, stderrWrite, outputRead[2];
    if(input.empty()) {
        stdinRead=Handle(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,0,nullptr));
        if(!stdinRead.value) throw std::runtime_error(lastError("NUL"));
    } else {
        HANDLE read=nullptr, write=nullptr;
        if(!CreatePipe(&read,&write,&inherit,DWORD(std::max<size_t>(4096,input.size()+1)))) throw std::runtime_error(lastError("input pipe"));
        stdinRead=Handle(read); Handle writer(write);
        SetHandleInformation(write,HANDLE_FLAG_INHERIT,0);
        DWORD wrote=0;
        if(!WriteFile(write,input.data(),DWORD(input.size()),&wrote,nullptr) || wrote!=input.size())
            throw std::runtime_error(lastError("input pipe"));
    }
    if(!log.empty()) {
        stdoutWrite=Handle(CreateFileW(wide(log).c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                                       &inherit,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(!stdoutWrite.value) throw std::runtime_error(lastError(log));
    } else {
        for(int i=0;i<2;++i) {
            HANDLE read=nullptr, write=nullptr;
            if(!CreatePipe(&read,&write,&inherit,0)) throw std::runtime_error(lastError("output pipe"));
            outputRead[i]=Handle(read); (i==0 ? stdoutWrite : stderrWrite)=Handle(write);
            SetHandleInformation(read,HANDLE_FLAG_INHERIT,0);
        }
    }
    const HANDLE errors=stderrWrite.value ? stderrWrite.value : stdoutWrite.value;
    // The child inherits these handles and no other the game holds.
    std::vector<HANDLE> inherited{stdinRead.value,stdoutWrite.value};
    if(errors!=stdoutWrite.value) inherited.push_back(errors);
    SIZE_T size=0;
    InitializeProcThreadAttributeList(nullptr,1,0,&size);
    std::vector<unsigned char> storage(size);
    auto* attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if(!InitializeProcThreadAttributeList(attributes,1,0,&size)) throw std::runtime_error(lastError("process attributes"));
    struct Cleanup { LPPROC_THREAD_ATTRIBUTE_LIST list; ~Cleanup() { DeleteProcThreadAttributeList(list); } } cleanup{attributes};
    if(!UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited.data(),inherited.size()*sizeof(HANDLE),nullptr,nullptr))
        throw std::runtime_error(lastError("process attributes"));
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb=sizeof startup;
    startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput=stdinRead.value;
    startup.StartupInfo.hStdOutput=stdoutWrite.value;
    startup.StartupInfo.hStdError=errors;
    startup.lpAttributeList=attributes;
    std::wstring line;
    for(const auto& argument:argv) appendQuoted(line,wide(argument));
    std::wstring block=environmentBlock(environment);
    const std::wstring application=wide(argv.at(0)), folder=wide(directory);
    Handle job(CreateJobObjectW(nullptr,nullptr));
    if(!job.value) throw std::runtime_error(lastError("job"));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
        |JOB_OBJECT_LIMIT_BREAKAWAY_OK;  // A benchmark goes on after the window that started it closes.
    if(!SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&limits,sizeof limits))
        throw std::runtime_error(lastError("job limits"));
    PROCESS_INFORMATION started{};
    // Suspended until it is in its job, so whatever it starts is in the job too.
    if(!CreateProcessW(application.c_str(),line.data(),nullptr,nullptr,TRUE,
                       CREATE_UNICODE_ENVIRONMENT|CREATE_NO_WINDOW|CREATE_SUSPENDED|CREATE_NEW_PROCESS_GROUP|EXTENDED_STARTUPINFO_PRESENT,
                       block.data(),folder.empty() ? nullptr : folder.c_str(),&startup.StartupInfo,&started))
        throw std::runtime_error(lastError(argv.at(0)));
    Handle thread(started.hThread), child(started.hProcess);
    if(!AssignProcessToJobObject(job.value,child.value)) {
        const std::string why=lastError("job");
        TerminateProcess(child.value,1);
        throw std::runtime_error(why);
    }
    ResumeThread(thread.value);
    Process result;
    result.process=reinterpret_cast<std::intptr_t>(child.release());
    result.job=reinterpret_cast<std::intptr_t>(job.release());
    for(int i=0;i<2;++i) if(outputRead[i].value) result.outputs[i]=reinterpret_cast<std::intptr_t>(outputRead[i].release());
    return result;
}
bool Process::exited() {
    if(done || process==-1) return true;
    const HANDLE h=reinterpret_cast<HANDLE>(process);
    if(WaitForSingleObject(h,0)!=WAIT_OBJECT_0) return false;
    DWORD status=0;
    code=GetExitCodeProcess(h,&status) ? int(status) : -1;
    done=true;
    return true;
}
std::string Process::ending() const { return "exited with status "+std::to_string(code); }
bool Process::read(int stream, std::string& text) {
    auto& h=outputs[stream==2 ? 1 : 0];
    if(h==-1) return false;
    const HANDLE pipe=reinterpret_cast<HANDLE>(h);
    char buffer[4096];
    for(;;) {
        DWORD available=0, got=0;
        if(!PeekNamedPipe(pipe,nullptr,0,nullptr,&available,nullptr)) { CloseHandle(pipe); h=-1; return false; }
        if(available==0) return true;
        if(!ReadFile(pipe,buffer,std::min<DWORD>(available,sizeof buffer),&got,nullptr) || got==0) { CloseHandle(pipe); h=-1; return false; }
        text.append(buffer,got);
    }
}
void Process::stopLater(int, int killAfterMs) {
    closeOutputs();
    if(process==-1 || exited()) return;
    std::thread([moved=std::move(*this),killAfterMs]() mutable {
        if(WaitForSingleObject(reinterpret_cast<HANDLE>(moved.process),DWORD(killAfterMs))!=WAIT_OBJECT_0)
            TerminateJobObject(reinterpret_cast<HANDLE>(moved.job),1);
    }).detach();
}

namespace {
using Socket=SOCKET;
const Socket noSocket=INVALID_SOCKET;
bool wouldBlock() { return WSAGetLastError()==WSAEWOULDBLOCK; }
void closeSocket(Socket s) { closesocket(s); }
void nonBlocking(Socket s) { u_long on=1; ioctlsocket(s,FIONBIO,&on); }
std::string socketError(const std::string& what) { return what+": socket error "+std::to_string(WSAGetLastError()); }
struct Winsock {
    Winsock() { WSADATA data; if(WSAStartup(MAKEWORD(2,2),&data)!=0) throw std::runtime_error("Windows sockets are unavailable"); }
    ~Winsock() { WSACleanup(); }
};
Socket openSocket() { return WSASocketW(AF_INET,SOCK_STREAM,IPPROTO_TCP,nullptr,0,WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT); }
Socket acceptSocket(Socket listener) { return accept(listener,nullptr,nullptr); }
constexpr int sendFlags=0;
}

#else
// ---- macOS and Linux --------------------------------------------------------------------------

#ifndef __APPLE__
// The desktop decides on Linux: most let a new window of the player's open in front by themselves.
bool bringToFront(int) { return true; }
#endif

namespace {
std::string errorText(const std::string& what, int error=errno) { return what+": "+std::strerror(error); }
void spawnCheck(int error, const std::string& what) { if(error) throw std::runtime_error(errorText(what,error)); }
struct Descriptor {
    int fd=-1;
    Descriptor()=default;
    explicit Descriptor(int value):fd(value) {}
    Descriptor(Descriptor&& other) noexcept:fd(std::exchange(other.fd,-1)) {}
    Descriptor& operator=(Descriptor&& other) noexcept {
        if(this!=&other) { if(fd>=0) ::close(fd); fd=std::exchange(other.fd,-1); }
        return *this;
    }
    ~Descriptor() { if(fd>=0) ::close(fd); }
    int release() { return std::exchange(fd,-1); }
};
// Both ends close-on-exec and at 10 or above, so the spawn's dup2 onto 0..2 cannot clobber one.
std::pair<Descriptor,Descriptor> pipePair() {
    int ends[2];
    if(::pipe(ends)!=0) throw std::runtime_error(errorText("cannot create a pipe"));
    const Descriptor first(ends[0]), second(ends[1]);
    std::pair<Descriptor,Descriptor> moved{Descriptor(::fcntl(first.fd,F_DUPFD_CLOEXEC,10)),Descriptor(::fcntl(second.fd,F_DUPFD_CLOEXEC,10))};
    if(moved.first.fd<0 || moved.second.fd<0) throw std::runtime_error(errorText("cannot create a pipe"));
    return moved;
}
void nonBlockingFD(int fd) {
    if(::fcntl(fd,F_SETFL,::fcntl(fd,F_GETFL)|O_NONBLOCK)<0) throw std::runtime_error(errorText("pipe"));
}
struct SpawnActions {
    posix_spawn_file_actions_t value;
    SpawnActions() { posix_spawn_file_actions_init(&value); }
    ~SpawnActions() { posix_spawn_file_actions_destroy(&value); }
};
struct SpawnAttributes {
    posix_spawnattr_t value;
    SpawnAttributes() { posix_spawnattr_init(&value); }
    ~SpawnAttributes() { posix_spawnattr_destroy(&value); }
};
bool sameName(const std::string& entry, const std::string& name) {
    return entry.size()>name.size() && entry[name.size()]=='=' && entry.compare(0,name.size(),name)==0;
}
}

Process::Process(Process&& other) noexcept
    :process(std::exchange(other.process,-1)),job(-1),done(other.done),code(other.code),signal(other.signal) {
    for(int i=0;i<2;++i) outputs[i]=std::exchange(other.outputs[i],-1);
}
Process& Process::operator=(Process&& other) noexcept {
    if(this!=&other) {
        release();
        process=std::exchange(other.process,-1);
        for(int i=0;i<2;++i) outputs[i]=std::exchange(other.outputs[i],-1);
        done=other.done; code=other.code; signal=other.signal;
    }
    return *this;
}
Process::~Process() { release(); }
void Process::release() { closeOutputs(); process=-1; }
void Process::closeOutputs() {
    for(auto& fd:outputs) if(fd>=0) { ::close(int(fd)); fd=-1; }
}

// In its own process group, SIGPIPE at its default, no signal blocked and, where the system offers
// it, no descriptor but 0..2.
Process Process::start(const std::vector<std::string>& argv, const Environment& environment,
                       const std::string& directory, const std::string& input, const std::string& log) {
    SpawnActions actions;
    Descriptor outputRead[2];
    std::pair<Descriptor,Descriptor> in;
    if(input.empty()) {
        spawnCheck(posix_spawn_file_actions_addopen(&actions.value,0,"/dev/null",O_RDONLY,0),"input");
    } else {
        // The input (a typed API key) goes into the pipe before the spawn: it fits the pipe's buffer.
        in=pipePair();
        nonBlockingFD(in.second.fd);
        for(size_t written=0;written<input.size();) {
            const ssize_t wrote=::write(in.second.fd,input.data()+written,input.size()-written);
            if(wrote>0) written+=size_t(wrote);
            else if(wrote<0 && errno==EINTR) continue;
            else throw std::runtime_error("the input does not fit its pipe");
        }
        ::close(in.second.release());
        spawnCheck(posix_spawn_file_actions_adddup2(&actions.value,in.first.fd,0),"input");
    }
    std::pair<Descriptor,Descriptor> out, err;
    if(!log.empty()) {
        spawnCheck(posix_spawn_file_actions_addopen(&actions.value,1,log.c_str(),O_WRONLY|O_CREAT|O_APPEND,0644),log);
        spawnCheck(posix_spawn_file_actions_adddup2(&actions.value,1,2),"output");
    } else {
        out=pipePair(); err=pipePair();
        nonBlockingFD(out.first.fd); nonBlockingFD(err.first.fd);
        spawnCheck(posix_spawn_file_actions_adddup2(&actions.value,out.second.fd,1),"output");
        spawnCheck(posix_spawn_file_actions_adddup2(&actions.value,err.second.fd,2),"output");
    }
    if(!directory.empty()) {
#if defined(__APPLE__) || (defined(__GLIBC__) && (__GLIBC__>2 || (__GLIBC__==2 && __GLIBC_MINOR__>=29)))
        spawnCheck(posix_spawn_file_actions_addchdir_np(&actions.value,directory.c_str()),directory);
#endif
    }
    SpawnAttributes attributes;
    short flags=POSIX_SPAWN_SETPGROUP|POSIX_SPAWN_SETSIGDEF|POSIX_SPAWN_SETSIGMASK;
#ifdef POSIX_SPAWN_CLOEXEC_DEFAULT
    flags|=POSIX_SPAWN_CLOEXEC_DEFAULT;
#endif
    spawnCheck(posix_spawnattr_setflags(&attributes.value,flags),"spawn attributes");
    spawnCheck(posix_spawnattr_setpgroup(&attributes.value,0),"process group");
    sigset_t defaults, mask; sigemptyset(&defaults); sigaddset(&defaults,SIGPIPE); sigemptyset(&mask);
    spawnCheck(posix_spawnattr_setsigdefault(&attributes.value,&defaults),"spawn signals");
    spawnCheck(posix_spawnattr_setsigmask(&attributes.value,&mask),"spawn signals");
    std::vector<std::string> entries;
    for(char** entry=environ;entry && *entry;++entry) entries.emplace_back(*entry);
    auto drop=[&](const std::string& name) {
        entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const std::string& e) { return sameName(e,name); }),entries.end());
    };
    for(const auto& [name,value]:environment.set) { drop(name); entries.push_back(name+"="+value); }
    for(const auto& name:environment.remove) drop(name);
    std::vector<char*> args, env;
    for(const auto& arg:argv) args.push_back(const_cast<char*>(arg.c_str()));
    for(const auto& entry:entries) env.push_back(const_cast<char*>(entry.c_str()));
    args.push_back(nullptr); env.push_back(nullptr);
    pid_t pid=-1;
    spawnCheck(posix_spawn(&pid,argv.at(0).c_str(),&actions.value,&attributes.value,args.data(),env.data()),argv.at(0));
    Process result;
    result.process=pid;
    if(log.empty()) { result.outputs[0]=out.first.release(); result.outputs[1]=err.first.release(); }
    return result;
}
bool Process::exited() {
    if(done || process<=0) return true;
    int raw=0;
    const pid_t got=::waitpid(pid_t(process),&raw,WNOHANG);
    if(got==0 || (got<0 && errno==EINTR)) return false;
    done=true;
    if(got==pid_t(process) && WIFEXITED(raw)) code=WEXITSTATUS(raw);
    else if(got==pid_t(process) && WIFSIGNALED(raw)) signal=WTERMSIG(raw);
    return true;
}
std::string Process::ending() const {
    return signal ? "was stopped by signal "+std::to_string(signal) : "exited with status "+std::to_string(code);
}
bool Process::read(int stream, std::string& text) {
    auto& fd=outputs[stream==2 ? 1 : 0];
    char buffer[4096];
    while(fd>=0) {
        const ssize_t got=::read(int(fd),buffer,sizeof buffer);
        if(got>0) { text.append(buffer,size_t(got)); continue; }
        if(got<0 && errno==EINTR) continue;
        if(got<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) return true;
        ::close(int(fd)); fd=-1;
    }
    return false;
}
void Process::stopLater(int askAfterMs, int killAfterMs) {
    closeOutputs();
    if(process<=0 || exited()) return;
    const pid_t pid=pid_t(process);
    process=-1;
    std::thread([pid,askAfterMs,killAfterMs] {
        for(int waited=0;waited<killAfterMs;waited+=100) {
            if(::waitpid(pid,nullptr,WNOHANG)!=0) return;
            if(waited>=askAfterMs && waited<askAfterMs+100) ::kill(-pid,SIGTERM);
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        ::kill(-pid,SIGKILL); ::waitpid(pid,nullptr,0);
    }).detach();
}

namespace {
using Socket=int;
const Socket noSocket=-1;
bool wouldBlock() { return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR; }
void closeSocket(Socket s) { ::close(s); }
void nonBlocking(Socket s) {
    ::fcntl(s,F_SETFL,::fcntl(s,F_GETFL)|O_NONBLOCK);
    ::fcntl(s,F_SETFD,FD_CLOEXEC);
#ifdef SO_NOSIGPIPE
    const int on=1; ::setsockopt(s,SOL_SOCKET,SO_NOSIGPIPE,&on,sizeof on);
#endif
}
std::string socketError(const std::string& what) { return errorText(what); }
struct Winsock {};
Socket openSocket() {
    const Socket s=::socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(s>=0) ::fcntl(s,F_SETFD,FD_CLOEXEC);
    return s;
}
Socket acceptSocket(Socket listener) { return ::accept(listener,nullptr,nullptr); }
#ifdef MSG_NOSIGNAL
constexpr int sendFlags=MSG_NOSIGNAL;
#else
constexpr int sendFlags=0;
#endif
}
#endif

// ---- The bridge connection (both) -------------------------------------------------------------

Channel::Channel() {
    static Winsock winsock;  // Once, for the game's life.
    const Socket s=openSocket();
    if(s==noSocket) throw std::runtime_error(socketError("cannot open the bridge connection"));
    listener=std::intptr_t(s);
    sockaddr_in address{};
    address.sin_family=AF_INET;
    address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    address.sin_port=0;
#ifdef _WIN32
    int length=sizeof address;
#else
    socklen_t length=sizeof address;
#endif
    if(::bind(s,reinterpret_cast<sockaddr*>(&address),sizeof address)!=0 || ::listen(s,4)!=0
       || ::getsockname(s,reinterpret_cast<sockaddr*>(&address),&length)!=0) {
        const std::string why=socketError("cannot open the bridge connection");
        closeSocket(s); listener=-1;
        throw std::runtime_error(why);
    }
    nonBlocking(s);
    listeningPort=ntohs(address.sin_port);
    secret=randomToken();
}
Channel::~Channel() {
    closePeer();
    if(listener!=-1) closeSocket(Socket(listener));
}
void Channel::closePeer() {
    if(peer!=-1) closeSocket(Socket(peer));
    peer=-1; greeting.clear();
}
bool Channel::receive(std::string& inbox) {
    if(closed) return false;
    if(peer==-1) {
        const Socket accepted=acceptSocket(Socket(listener));
        if(accepted==noSocket) return true;
        nonBlocking(accepted);
        const int on=1;
        ::setsockopt(accepted,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<const char*>(&on),sizeof on);
        peer=std::intptr_t(accepted);
    }
    char buffer[65536];
    for(;;) {
        const auto got=::recv(Socket(peer),buffer,int(sizeof buffer),0);
        if(got>0) {
            if(verified) { inbox.append(buffer,size_t(got)); continue; }
            // The first line is the token: a client without it is not the bridge.
            greeting.append(buffer,size_t(got));
            const size_t end=greeting.find('\n');
            if(end==std::string::npos) {
                if(greeting.size()>secret.size()+1) closePeer();
                else continue;
                return true;
            }
            if(greeting.compare(0,end,secret)!=0) { closePeer(); return true; }
            verified=true;
            inbox.append(greeting,end+1,std::string::npos);
            greeting.clear();
            closeSocket(Socket(listener)); listener=-1;
            continue;
        }
        if(got<0 && wouldBlock()) return true;
        if(!verified) { closePeer(); return true; }  // An unverified client went away; keep listening.
        closed=true;
        return false;
    }
}
bool Channel::send(std::string& outbox) {
    if(closed) return false;
    if(!verified) return true;
    while(!outbox.empty()) {
        const auto sent=::send(Socket(peer),outbox.data(),int(std::min<size_t>(outbox.size(),1u<<20)),sendFlags);
        if(sent>0) { outbox.erase(0,size_t(sent)); continue; }
        if(sent<0 && wouldBlock()) return true;
        closed=true;
        return false;
    }
    return true;
}

} // namespace AgentSeat::System
