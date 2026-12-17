#pragma once
#ifndef VOLCANO_PLATFORM_OS_H
#define VOLCANO_PLATFORM_OS_H

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct GLFWwindow;
struct GLFWmonitor;

namespace Volcano::Platform {

// The one place OS headers (<windows.h>, POSIX/Linux APIs) are allowed.
// Implemented per platform in OSWindows.cpp / OSPosix.cpp (Linux and macOS); everything else
// in the client calls through here.
class OS
{
public:
    using CrashHandler = void (*)(const std::string& reason);

    // Private (committed) bytes of this process. Not the working set, which
    // Windows trims under memory pressure and reads absurdly low.
    static uint64_t GetProcessMemoryUsageBytes();
    // Physical RAM the system could hand out right now.
    static uint64_t GetAvailablePhysicalMemoryBytes();
    static std::string GetCpuModel();
    static std::string GetExecutablePath();
    // Installed system fonts for characters the UI font lacks (symbols, box
    // drawing, emoji), in priority order. Only paths that exist.
    static std::vector<std::string> GetFallbackFontPaths();
    static bool IsDebuggerAttached();

    // Raises this process's scheduling priority one step above normal
    // (Windows: ABOVE_NORMAL_PRIORITY_CLASS; Linux: nice -5, which needs
    // privileges and is skipped otherwise), so background apps compete less
    // with the render thread on low-core machines. Returns whether it took effect.
    static bool SetAboveNormalPriority();

    // Sets how long this process's memory pages are kept before the system trims them for other apps: 1 (very low) to 5
    // (normal, the default). Higher keeps the process resident under memory pressure. Windows only (SetProcessInformation);
    // returns false elsewhere or when the system refuses.
    static bool SetMemoryPriority(int level);

    // Asks the GPU scheduler to favour this process's work: 0 idle, 1 below normal, 2 normal (the default), 3 above
    // normal, 4 high. Windows only (D3DKMTSetProcessSchedulingPriorityClass), where the two top levels need the
    // "increase scheduling priority" right, which ordinary users usually lack. Returns whether the system accepted it;
    // `status` receives the NTSTATUS on Windows.
    static bool SetGpuPriority(int level, long* status = nullptr);

    // Sleeps with sub-millisecond precision (std::this_thread::sleep_for
    // rounds up to Windows' 15.6 ms scheduler tick, capping FPS at ~64).
    static void PreciseSleep(int64_t microseconds);

    // Symbolized call stack of the calling thread, one frame per line.
    static std::string CaptureStackTrace(int skipFrames);

    // Routes native crashes (access violation / SIGSEGV, SIGBUS, SIGFPE,
    // SIGILL) to handler with a short description.
    static void InstallNativeCrashHandler(CrashHandler handler);

    // Starts a process that outlives this one. Returns false on failure.
    static bool LaunchDetached(const std::string& executable, const std::vector<std::string>& args);

    // Windows GUI builds start without a console. When launched from a terminal this joins it, so logs still print
    // there; with output already redirected, or a double click, it does nothing. A no-op elsewhere. Call first.
    static void AttachParentConsole();

    // Blocking error dialog. Falls back to stderr where no dialog is available.
    static void ShowErrorDialog(const std::string& title, const std::string& message);

    // Downloads `url` (https) into `body`, following redirects and checking the server's certificate against the system's
    // trust store. `progress(received, total)` runs as data arrives (total is 0 when unknown). Blocking, thread safe.
    // Returns false with a reason in `error`. `allowPlainHttp` also accepts http:// addresses, for downloads the caller
    // verifies itself (a server resource pack, checked against its hash).
    static bool HttpGet(const std::string& url, std::vector<uint8_t>& body, std::string& error,
        const std::function<void(uint64_t received, uint64_t total)>& progress = nullptr, bool allowPlainHttp = false);

    // One https request with any method, headers ("Name: value") and body. Returns true when a response arrived, whatever its
    // status (`status`, and `response` holds the body, error bodies included); false with a reason in `error` otherwise.
    // Blocking, thread safe.
    static bool HttpRequest(const std::string& method, const std::string& url, const std::vector<std::string>& headers,
        const std::string& requestBody, int& status, std::vector<uint8_t>& response, std::string& error,
        const std::function<void(uint64_t received, uint64_t total)>& progress = nullptr, bool allowPlainHttp = false);

    // Opens an http or https address in the default browser. Anything else is refused (false).
    static bool OpenUrl(const std::string& url);

    // DNS SRV lookup for "_minecraft._tcp.<host>" - how vanilla reaches servers
    // like Aternos that publish their real address in DNS instead of the
    // address the player typed. On success returns the record's target host
    // and port. Blocking; false when no record exists or the query fails.
    static bool ResolveMinecraftSrv(const std::string& host, std::string& target, uint16_t& port);

    // Blocking Yes/No dialog with exactly the given title and message. Returns true for Yes. Without a dialog it asks
    // on the terminal.
    static bool ShowYesNoDialog(const std::string& title, const std::string& message);

    // Blocking yes/no prompt. Returns true for the agree answer. `agreeLabel` names it in the text where the dialog
    // can't relabel its buttons; without a dialog it asks on the terminal.
    static bool ShowConsentDialog(const std::string& title, const std::string& message, const std::string& agreeLabel);

    // Buffered raw mouse input (Windows: GetRawInputBuffer, one batched read
    // per frame instead of one message per mouse report). Returns false where
    // unsupported; callers then fall back to GLFW's own raw motion.
    static bool EnableBufferedRawMouse(GLFWwindow* window);
    // Adds all raw motion since the last call to dx/dy. Call right before
    // glfwPollEvents, on the window's thread.
    static void ReadBufferedRawMouse(double& dx, double& dy);

    // Makes `window` a borderless window covering all of `monitor` (its full rectangle, not the work area, so it
    // goes over a taskbar on any edge). That is what lets the compositor treat it as fullscreen and present it
    // directly, and what capture tools such as OBS expect. Leaves exclusive fullscreen or a maximized state first.
    // Returns false where the platform has nothing better than GLFW's generic calls; callers then use those.
    static bool PlaceBorderlessWindow(GLFWwindow* window, GLFWmonitor* monitor);

    // Edge length in pixels of the user's normal mouse cursor on `window`'s display, honoring their OS cursor-size
    // setting and display scaling (Windows: the Cursor size accessibility setting x DPI; Linux: XCURSOR_SIZE x content
    // scale). Never below 16.
    static int GetSystemCursorSize(GLFWwindow* window);
    // Replaces `window`'s arrow with the PNG at `path` (e.g. "resources/cursor.png"; hotspot = the click point in the
    // source image's pixels). The image is scaled to the user's cursor size, so its dimensions don't matter, and a
    // .ico isn't needed. Returns false and leaves the system cursor in place if the file can't be read or decoded.
    static bool SetWindowCursor(GLFWwindow* window, const std::string& path, int hotspotX, int hotspotY);
    // Shows one of GLFW's standard cursors (GLFW_IBEAM_CURSOR, ...) on `window`, or the custom arrow from
    // SetWindowCursor again for 0.
    static void SetStandardCursor(GLFWwindow* window, int glfwShape);

    // Mod library extension for this platform, with the dot (".dll" / ".so").
    static const char* GetObjectExtension();
    // Loads a DLL / shared object by path. Returns an opaque handle, or
    // nullptr if it failed to load or is the wrong type for this platform.
    static void* LoadObject(const std::string& path);
    // Address of an exported symbol, or nullptr.
    static void* GetObjectSymbol(void* handle, const std::string& name);
    static void UnloadObject(void* handle);
};

} // namespace Volcano::Platform

#endif
