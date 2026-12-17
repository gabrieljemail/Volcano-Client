// Linux and macOS: everything POSIX is shared, the few calls that differ sit under #ifdef __APPLE__.
#if defined(__linux__) || defined(__APPLE__)

#include <cctype>
#include <cerrno>
#include <csignal>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <fstream>
#include <iterator>
#include <spawn.h>
#include <string>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <arpa/nameser.h>
#include <netdb.h>
#include <resolv.h>
#include <vector>
#include <GLFW/glfw3.h>
#include "OS.hpp"

#ifdef __APPLE__
#include <mach/mach.h>
#include <mach-o/dyld.h>
#include <sys/sysctl.h>
#endif

extern char** environ;

namespace Volcano::Platform {

namespace
{
OS::CrashHandler nativeCrashHandler = nullptr;

void OnFatalSignal(int signal)
{
    std::string reason = std::string("Native crash: ") + strsignal(signal) + " (signal " + std::to_string(signal) + ").";
    if (nativeCrashHandler) nativeCrashHandler(reason);
    std::_Exit(128 + signal);
}

#ifdef __APPLE__
// "3   VolcanoClient   0x0000 __ZN7Volcano3FooEv + 26" -> "Volcano::Foo() + 26"
std::string Demangle(const char* frame)
{
    const char* start = std::strstr(frame, " __Z"); // Mach-O prefixes C++ symbols with an extra underscore.
    if (!start) return frame;
    start += 2;
    const char* end = std::strchr(start, ' ');
    std::string mangled = end ? std::string(start, end) : std::string(start);

    int status = 0;
    char* demangled = abi::__cxa_demangle(mangled.c_str(), nullptr, nullptr, &status);
    std::string name = status == 0 && demangled ? demangled : mangled;
    std::free(demangled);
    return name + (end ? std::string(end) : std::string());
}
#else
// "binary(_ZN7Volcano3FooEv+0x1a) [0x...]" -> "Volcano::Foo() + 0x1a"
std::string Demangle(const char* frame)
{
    const char* open = std::strchr(frame, '(');
    const char* plus = open ? std::strchr(open, '+') : nullptr;
    if (!open || !plus || plus == open + 1) return frame;

    std::string mangled(open + 1, plus);
    int status = 0;
    char* demangled = abi::__cxa_demangle(mangled.c_str(), nullptr, nullptr, &status);
    std::string name = status == 0 && demangled ? demangled : mangled;
    std::free(demangled);

    const char* close = std::strchr(plus, ')');
    return name + " " + std::string(plus, close ? close : plus + std::strlen(plus));
}
#endif

bool RunDialogTool(const std::vector<std::string>& args)
{
    std::vector<char*> argv;
    for (const std::string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);

    pid_t pid;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) return false;
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) && WEXITSTATUS(status) != 127;
}

// Runs a dialog tool and returns its exit code (0 is Yes), or -1 when it isn't installed.
int RunDialogToolStatus(const std::vector<std::string>& args)
{
    std::vector<char*> argv;
    for (const std::string& arg : args) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);

    pid_t pid;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0) return -1;
    int status = 0;
    waitpid(pid, &status, 0);
    if (!WIFEXITED(status) || WEXITSTATUS(status) == 127) return -1;
    return WEXITSTATUS(status);
}

// HttpGet reads through a pipe, which carries no size, so ask for it first: the Content-Length of the final response.
uint64_t RemoteSize(const std::string& url)
{
    FILE* pipe = popen(("curl -fsSIL --max-redirs 5 '" + url + "' 2>/dev/null").c_str(), "r");
    if (pipe == nullptr) return 0;
    std::string headers;
    char buffer[4096];
    size_t read;
    while ((read = fread(buffer, 1, sizeof(buffer), pipe)) > 0) headers.append(buffer, read);
    pclose(pipe);

    uint64_t size = 0;
    size_t position = 0;
    while (position < headers.size())
    {
        size_t end = headers.find('\n', position);
        if (end == std::string::npos) end = headers.size();
        std::string line = headers.substr(position, end - position);
        position = end + 1;
        for (char& c : line) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (line.rfind("http/", 0) == 0) size = 0; // A new response in the redirect chain.
        else if (line.rfind("content-length:", 0) == 0) size = std::strtoull(line.c_str() + 15, nullptr, 10);
    }
    return size;
}
}

#ifdef __APPLE__
uint64_t OS::GetProcessMemoryUsageBytes()
{
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS) return 0;
    return info.phys_footprint;
}

uint64_t OS::GetAvailablePhysicalMemoryBytes()
{
    vm_statistics64_data_t stats{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count) != KERN_SUCCESS) return 0;
    return (static_cast<uint64_t>(stats.free_count) + stats.inactive_count) * static_cast<uint64_t>(getpagesize());
}

std::string OS::GetCpuModel()
{
    char brand[256]{};
    size_t size = sizeof(brand);
    if (sysctlbyname("machdep.cpu.brand_string", brand, &size, nullptr, 0) != 0) return "";
    return brand;
}

std::string OS::GetExecutablePath()
{
    char path[4096];
    uint32_t size = sizeof(path);
    return _NSGetExecutablePath(path, &size) == 0 ? std::string(path) : "";
}

std::vector<std::string> OS::GetFallbackFontPaths()
{
    std::vector<std::string> paths;
    for (const char* path : {
        "/System/Library/Fonts/Apple Symbols.ttf",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf" })
    {
        if (access(path, R_OK) == 0) paths.emplace_back(path);
    }
    return paths;
}
#else
uint64_t OS::GetProcessMemoryUsageBytes()
{
    std::ifstream statm("/proc/self/statm");
    uint64_t totalPages = 0, residentPages = 0;
    if (!(statm >> totalPages >> residentPages)) return 0;
    return residentPages * static_cast<uint64_t>(sysconf(_SC_PAGESIZE));
}

uint64_t OS::GetAvailablePhysicalMemoryBytes()
{
    std::ifstream meminfo("/proc/meminfo");
    std::string key;
    uint64_t kilobytes = 0;
    while (meminfo >> key >> kilobytes) {
        if (key == "MemAvailable:") return kilobytes * 1024;
        meminfo.ignore(256, '\n');
    }
    return 0;
}

std::string OS::GetCpuModel()
{
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::string line;
    while (std::getline(cpuinfo, line))
    {
        if (line.rfind("model name", 0) != 0) continue;
        size_t colon = line.find(':');
        return colon == std::string::npos ? "" : line.substr(colon + 1);
    }
    return "";
}

std::string OS::GetExecutablePath()
{
    char path[4096];
    ssize_t length = readlink("/proc/self/exe", path, sizeof(path) - 1);
    return length > 0 ? std::string(path, static_cast<size_t>(length)) : "";
}

std::vector<std::string> OS::GetFallbackFontPaths()
{
    // Common distro locations; color-bitmap emoji fonts (NotoColorEmoji)
    // can't be rasterized here, so only outline fonts are listed.
    std::vector<std::string> paths;
    for (const char* path : {
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
        "/usr/share/fonts/truetype/noto/NotoSansSymbols2-Regular.ttf",
        "/usr/share/fonts/noto/NotoSansSymbols2-Regular.ttf" })
    {
        if (access(path, R_OK) == 0) paths.emplace_back(path);
    }
    return paths;
}
#endif

bool OS::SetMemoryPriority(int)
{
    return false; // No per-process page priority on Linux or macOS.
}

bool OS::SetGpuPriority(int, long*)
{
    return false; // No GPU scheduling classes outside Windows.
}

bool OS::SetAboveNormalPriority()
{
    // Lowering nice below 0 needs CAP_SYS_NICE (or an rlimit); without it this just fails.
    return setpriority(PRIO_PROCESS, 0, -5) == 0;
}

bool OS::IsDebuggerAttached()
{
#ifdef __APPLE__
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid() };
    kinfo_proc info{};
    size_t size = sizeof(info);
    if (sysctl(mib, 4, &info, &size, nullptr, 0) != 0) return false;
    return (info.kp_proc.p_flag & P_TRACED) != 0;
#else
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line))
    {
        if (line.rfind("TracerPid:", 0) == 0) return std::atoi(line.c_str() + 10) != 0;
    }
    return false;
#endif
}

void OS::PreciseSleep(int64_t microseconds)
{
    if (microseconds <= 0) return;
    timespec duration{ static_cast<time_t>(microseconds / 1000000), static_cast<long>((microseconds % 1000000) * 1000) };
    while (nanosleep(&duration, &duration) == -1 && errno == EINTR) {}
}

std::string OS::CaptureStackTrace(int skipFrames)
{
    void* frames[48];
    int count = backtrace(frames, 48);
    char** symbols = backtrace_symbols(frames, count);

    std::string trace;
    for (int i = skipFrames + 1; i < count; i++)
    {
        trace += "  " + (symbols ? Demangle(symbols[i]) : std::string("?")) + "\n";
    }
    std::free(symbols);
    return trace;
}

void OS::InstallNativeCrashHandler(CrashHandler handler)
{
    nativeCrashHandler = handler;
    for (int signal : { SIGSEGV, SIGBUS, SIGFPE, SIGILL })
    {
        std::signal(signal, OnFatalSignal);
    }
}

bool OS::LaunchDetached(const std::string& executable, const std::vector<std::string>& args)
{
    std::vector<std::string> all{ executable };
    all.insert(all.end(), args.begin(), args.end());
    std::vector<char*> argv;
    for (const std::string& arg : all) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);

    pid_t pid;
    return posix_spawn(&pid, executable.c_str(), nullptr, nullptr, argv.data(), environ) == 0;
}

#ifdef __APPLE__
namespace
{
// Quotes text as an AppleScript expression; line breaks become `linefeed` so they survive the command line.
std::string AppleScriptQuote(const std::string& text)
{
    std::string out = "(\"";
    for (char c : text)
    {
        if (c == '\r') continue;
        if (c == '\n')
        {
            out += "\" & linefeed & \"";
            continue;
        }
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\")";
}
}
#endif

void OS::ShowErrorDialog(const std::string& title, const std::string& message)
{
#ifdef __APPLE__
    if (RunDialogTool({ "osascript", "-e", "display dialog " + AppleScriptQuote(message) + " with title " + AppleScriptQuote(title)
        + " buttons {\"OK\"} default button \"OK\" with icon stop" })) return;
#else
    // No universal Linux dialog API: try the common desktop tools, then stderr.
    if (RunDialogTool({ "zenity", "--error", "--title=" + title, "--text=" + message })) return;
    if (RunDialogTool({ "kdialog", "--title", title, "--error", message })) return;
#endif
    std::fprintf(stderr, "%s\n\n%s\n", title.c_str(), message.c_str());
}

bool OS::PlaceBorderlessWindow(GLFWwindow*, GLFWmonitor*)
{
    // Not done yet: callers fall back to an undecorated window. The compositor-visible way is a fullscreen request
    // (glfwSetWindowMonitor with the monitor at its current mode, which is _NET_WM_STATE_FULLSCREEN on X11 and
    // xdg_toplevel.set_fullscreen on Wayland), which needs testing on Linux before it goes here.
    return false;
}

bool OS::EnableBufferedRawMouse(GLFWwindow*)
{
    return false; // No batched equivalent; GLFW's XInput2 raw motion is used instead.
}

void OS::ReadBufferedRawMouse(double&, double&)
{}

const char* OS::GetObjectExtension()
{
#ifdef __APPLE__
    return ".dylib";
#else
    return ".so";
#endif
}

bool OS::HttpRequest(const std::string& method, const std::string& url, const std::vector<std::string>& headers,
    const std::string& requestBody, int& status, std::vector<uint8_t>& response, std::string& error,
    const std::function<void(uint64_t, uint64_t)>& progress, bool /*allowPlainHttp*/)
{
    response.clear();
    status = 0;
    if (url.rfind("https://", 0) != 0 || url.find_first_of("\"\\\r\n") != std::string::npos)
    {
        error = "Not a valid https address: " + url;
        return false;
    }

    // Headers and body go through files (mode 0600), not argv, since they carry tokens.
    char configName[] = "/tmp/volcano-http-XXXXXX";
    char bodyName[] = "/tmp/volcano-body-XXXXXX";
    char outName[] = "/tmp/volcano-out-XXXXXX";
    int configFd = mkstemp(configName);
    int bodyFd = mkstemp(bodyName);
    int outFd = mkstemp(outName);
    auto cleanup = [&]
    {
        for (int fd : { configFd, bodyFd, outFd })
        {
            if (fd >= 0) close(fd);
        }
        unlink(configName);
        unlink(bodyName);
        unlink(outName);
    };
    if (configFd < 0 || bodyFd < 0 || outFd < 0)
    {
        cleanup();
        error = "Couldn't create temporary files.";
        return false;
    }

    auto escape = [](const std::string& text)
    {
        std::string out;
        for (char c : text)
        {
            if (c == '\r' || c == '\n') continue;
            if (c == '"' || c == '\\') out += '\\';
            out += c;
        }
        return out;
    };
    std::string config = "url = \"" + url + "\"\nrequest = \"" + escape(method) + "\"\nlocation\nmax-redirs = 5\nsilent\n"
        "show-error\noutput = \"" + outName + "\"\nwrite-out = \"%{http_code}\"\n";
    for (const std::string& header : headers) config += "header = \"" + escape(header) + "\"\n";
    if (!requestBody.empty())
    {
        if (write(bodyFd, requestBody.data(), requestBody.size()) < 0)
        {
            cleanup();
            error = "Couldn't write the request.";
            return false;
        }
        config += std::string("data-binary = \"@") + bodyName + "\"\n";
    }
    if (write(configFd, config.data(), config.size()) < 0)
    {
        cleanup();
        error = "Couldn't write the request.";
        return false;
    }

    FILE* pipe = popen((std::string("curl -K ") + configName + " 2>/dev/null").c_str(), "r");
    if (pipe == nullptr)
    {
        cleanup();
        error = "Couldn't run curl; install it to sign in.";
        return false;
    }
    char code[16]{};
    size_t codeLength = fread(code, 1, sizeof(code) - 1, pipe);
    int exitStatus = pclose(pipe);
    status = codeLength > 0 ? std::atoi(code) : 0;

    std::ifstream file(outName, std::ios::binary);
    response.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    cleanup();
    if (exitStatus != 0 || status == 0)
    {
        error = "The request failed (curl exit " + std::to_string(exitStatus) + ").";
        return false;
    }
    if (progress) progress(response.size(), response.size());
    return true;
}

bool OS::HttpGet(const std::string& url, std::vector<uint8_t>& body, std::string& error,
    const std::function<void(uint64_t, uint64_t)>& progress, bool allowPlainHttp)
{
    body.clear();

    // Only plain http(s) addresses reach the shell, so nothing in the URL can be read as a command.
    bool safe = url.rfind("https://", 0) == 0 || (allowPlainHttp && url.rfind("http://", 0) == 0);
    for (char c : url)
    {
        if (!(std::isalnum(static_cast<unsigned char>(c)) || std::strchr("-._~:/?&=%", c) != nullptr)) safe = false;
    }
    if (!safe)
    {
        error = "Not a valid https address: " + url;
        return false;
    }

    const uint64_t total = progress ? RemoteSize(url) : 0;

    // curl checks certificates against the system's CA store, which is the point.
    FILE* pipe = popen(("curl -fsSL --max-redirs 5 '" + url + "' 2>/dev/null").c_str(), "r");
    if (pipe == nullptr)
    {
        error = "Couldn't run curl; install it to download.";
        return false;
    }
    uint8_t buffer[65536];
    size_t read;
    while ((read = fread(buffer, 1, sizeof(buffer), pipe)) > 0)
    {
        body.insert(body.end(), buffer, buffer + read);
        if (progress) progress(body.size(), total);
    }
    int status = pclose(pipe);
    if (status != 0 || body.empty())
    {
        error = "The download failed (curl exit " + std::to_string(status) + ").";
        body.clear();
        return false;
    }
    return true;
}

bool OS::OpenUrl(const std::string& url)
{
    if (url.rfind("https://", 0) != 0 && url.rfind("http://", 0) != 0) return false;
#ifdef __APPLE__
    return RunDialogToolStatus({ "open", url }) == 0;
#else
    return RunDialogToolStatus({ "xdg-open", url }) == 0;
#endif
}

// A DNS message header is always 12 bytes (RFC 1035 4.1.1). NS_HFIXEDSIZE is
// not declared by the resolver headers on Linux or macOS.
static constexpr int kDnsHeaderBytes = 12;

bool OS::ResolveMinecraftSrv(const std::string& host, std::string& target, uint16_t& port)
{
    std::string query = "_minecraft._tcp." + host;
    std::vector<uint8_t> message(4096);
    int length = res_search(query.c_str(), ns_c_in, ns_t_srv,
        reinterpret_cast<uint8_t*>(message.data()), static_cast<int>(message.size()));
    if (length < kDnsHeaderBytes || length > static_cast<int>(message.size())) return false;

    const uint8_t* data = message.data();
    const size_t end = static_cast<size_t>(length);
    auto word = [&](size_t offset) { return static_cast<uint16_t>((data[offset] << 8) | data[offset + 1]); };

    // Skip the header's question section, then walk the answers for the SRV record.
    size_t pos = kDnsHeaderBytes;
    const uint16_t questions = word(4);
    const uint16_t answers = word(6);
    auto skipName = [&]() {
        while (pos < end)
        {
            uint8_t len = data[pos];
            if (len == 0) { pos++; return; }
            if ((len & 0xC0) == 0xC0) { pos += 2; return; } // A pointer ends the name.
            pos += 1 + len;
        }
    };
    for (uint16_t i = 0; i < questions && pos < end; i++)
    {
        skipName();
        pos += 4; // qtype + qclass
    }
    for (uint16_t i = 0; i < answers && pos + 12 <= end; i++)
    {
        skipName();
        if (pos + 10 > end) return false;
        uint16_t type = word(pos);
        pos += 8; // type + class + ttl
        uint16_t rdlength = word(pos);
        pos += 2;
        if (type == ns_t_srv && rdlength >= 6 && pos + rdlength <= end)
        {
            char name[256];
            if (dn_expand(data, data + end, data + pos + 6, name, sizeof(name)) >= 0 && name[0] != '\0')
            {
                target = name;
                port = word(pos + 4);
                return true;
            }
        }
        pos += rdlength;
    }
    return false;
}

bool OS::ShowYesNoDialog(const std::string& title, const std::string& message)
{
    // Desktop tools first (exit code 0 is Yes), then the terminal.
#ifdef __APPLE__
    // Declining or closing the dialog raises an error, which osascript reports as exit code 1.
    int status = RunDialogToolStatus({ "osascript", "-e", "if button returned of (display dialog " + AppleScriptQuote(message)
        + " with title " + AppleScriptQuote(title) + " buttons {\"No\", \"Yes\"} default button \"Yes\") is not \"Yes\" then error number 1" });
#else
    int status = RunDialogToolStatus({ "zenity", "--question", "--title=" + title, "--text=" + message });
    if (status < 0) status = RunDialogToolStatus({ "kdialog", "--title", title, "--yesno", message });
#endif
    if (status >= 0) return status == 0;
    std::fprintf(stderr, "%s\n\n%s\n\nType \"yes\" to accept, anything else to decline: ", title.c_str(), message.c_str());
    char reply[16] = {};
    if (std::fgets(reply, sizeof(reply), stdin) == nullptr) return false;
    return std::strncmp(reply, "yes", 3) == 0;
}

bool OS::ShowConsentDialog(const std::string& title, const std::string& message, const std::string& agreeLabel)
{
#ifdef __APPLE__
    // The agree button is the default; Quit (or closing the dialog) raises an error, which is exit code 1.
    int status = RunDialogToolStatus({ "osascript", "-e", "if button returned of (display dialog " + AppleScriptQuote(message)
        + " with title " + AppleScriptQuote(title) + " buttons {\"Quit\", " + AppleScriptQuote(agreeLabel) + "} default button "
        + AppleScriptQuote(agreeLabel) + ") is not " + AppleScriptQuote(agreeLabel) + " then error number 1" });
    if (status >= 0) return status == 0;
#endif
    std::fprintf(stderr, "%s\n\n%s\n\nType \"yes\" to \"%s\", anything else to quit: ", title.c_str(), message.c_str(), agreeLabel.c_str());
    char answer[16] = {};
    if (std::fgets(answer, sizeof(answer), stdin) == nullptr) return false;
    return std::strncmp(answer, "yes", 3) == 0;
}

void OS::AttachParentConsole() {}

int OS::GetSystemCursorSize(GLFWwindow* window)
{
    // XCURSOR_SIZE is what X11/Wayland desktops export for the cursor theme size (24 when unset).
    int size = 24;
    if (const char* env = std::getenv("XCURSOR_SIZE")) size = std::atoi(env) > 0 ? std::atoi(env) : size;
    float scaleX = 1.0f, scaleY = 1.0f;
#ifndef __APPLE__
    if (window != nullptr) glfwGetWindowContentScale(window, &scaleX, &scaleY);
#endif
    size = static_cast<int>(size * (scaleX > 0.0f ? scaleX : 1.0f));
    return size < 16 ? 16 : size;
}

void* OS::LoadObject(const std::string& path)
{
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
}

void* OS::GetObjectSymbol(void* handle, const std::string& name)
{
    return dlsym(handle, name.c_str());
}

void OS::UnloadObject(void* handle)
{
    dlclose(handle);
}

} // namespace Volcano::Platform

#endif
