// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "single_instance.h"

#if defined(_WIN32)

#    include <windows.h>

#    include <atomic>
#    include <cstdint>
#    include <thread>

namespace mp3 {
namespace {

// "Local\" scopes both names to the logon session: two users on the same
// machine each get their own instance, which is what "one player per user"
// means.  A "Global\" name would make the second user's launch silently do
// nothing.
constexpr wchar_t kMutexName[] = L"Local\\MusicPlayer3.SingleInstance";
constexpr wchar_t kMappingName[] = L"Local\\MusicPlayer3.MainWindow";
constexpr wchar_t kActivateEventName[] = L"Local\\MusicPlayer3.Activate";

// What the first instance publishes so a later launch can find its window
// without guessing: the owning process id and its main window handle.  The
// handle is stored as a 64-bit integer rather than HWND so the layout does not
// depend on the pointer size the compiler happens to pick.
//
// `window` is atomic because two threads of the owning process touch it -- the
// GUI thread publishes it, the guard thread reads it -- and the mapping is shared
// with another process.  Lock-free on x64, which is what makes it usable across
// processes at all; the static_assert below refuses to build where it is not.
struct SharedWindow {
    std::uint32_t pid;
    std::uint32_t reserved;
    std::atomic<std::uint64_t> window;
};
static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
              "the window handle is shared across processes and must be lock-free");

HANDLE g_mutex = nullptr;
HANDLE g_mapping = nullptr;
HANDLE g_activate = nullptr;
SharedWindow* g_shared = nullptr;
std::atomic<bool> g_stopping{false};
std::thread g_raise_thread;

/// Brings our own main window forward.
///
/// Runs on the guard thread, not the GUI thread -- ShowWindow and
/// SetForegroundWindow are not thread-affine, so that is fine, and it keeps the
/// GUI thread free of a blocking wait.
void raise_window(HWND window)
{
    if (IsWindow(window) == FALSE) return;

    ShowWindow(window, IsIconic(window) != FALSE ? SW_RESTORE : SW_SHOW);
    BringWindowToTop(window);
    // Succeeds because the launching process called AllowSetForegroundWindow
    // for us before signalling.  If it did not, Windows still restores and
    // stacks the window; only the foreground hand-off is refused.
    SetForegroundWindow(window);
}

/// Waits for a later launch to ask for the window, then raises it.
void raise_thread_main()
{
    while (!g_stopping.load(std::memory_order_relaxed)) {
        const DWORD waited = WaitForSingleObject(g_activate, 500);
        if (waited != WAIT_OBJECT_0) continue;
        if (g_stopping.load(std::memory_order_relaxed)) break;
        // Cleared before the (possibly long) wait for the window, so a request
        // arriving meanwhile sets it again and is handled on the next pass.
        ResetEvent(g_activate);

        // A launch can arrive while this process is still starting up: the pid
        // is published before the window exists.  Wait for it rather than
        // dropping the request -- the whole point is that the second launch
        // never gets its own window.
        HWND window = nullptr;
        for (int attempt = 0; attempt < 100; ++attempt) {
            // Re-read every time: the window can be recreated (platform
            // recreation, full screen toggles) and the second launch must reach
            // the current one.
            window = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(
                g_shared->window.load(std::memory_order_acquire)));
            if (window != nullptr && IsWindow(window) != FALSE) break;
            if (g_stopping.load(std::memory_order_relaxed)) return;
            Sleep(20);
        }
        if (window != nullptr && IsWindow(window) != FALSE) raise_window(window);
    }
}

/// Second-instance path: hand our foreground rights to the running copy and ask
/// it to come forward.  Returns true when that copy was actually told to.
bool ask_running_instance_to_raise()
{
    HANDLE mapping = OpenFileMappingW(FILE_MAP_READ, FALSE, kMappingName);
    if (mapping == nullptr) return false;

    const auto* shared = static_cast<const SharedWindow*>(
        MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, sizeof(SharedWindow)));
    if (shared == nullptr) {
        CloseHandle(mapping);
        return false;
    }

    const DWORD pid = shared->pid;
    UnmapViewOfFile(shared);
    CloseHandle(mapping);

    if (pid == 0) return false;

    // Grant the running instance the right to take the foreground.  Without this
    // Windows would refuse its SetForegroundWindow, because the process that
    // owns the foreground is *us* -- and we are about to exit.
    AllowSetForegroundWindow(pid);

    HANDLE activate = OpenEventW(EVENT_MODIFY_STATE, FALSE, kActivateEventName);
    if (activate == nullptr) return false;
    SetEvent(activate);
    CloseHandle(activate);
    return true;
}

/// Releases everything.  Runs from a static destructor on normal exit; after a
/// forced kill the kernel closes the handles for us, which is the same result.
void release_all()
{
    g_stopping.store(true, std::memory_order_relaxed);
    if (g_activate != nullptr) SetEvent(g_activate);  // wake the wait out
    if (g_raise_thread.joinable()) g_raise_thread.join();

    if (g_shared != nullptr) {
        UnmapViewOfFile(g_shared);
        g_shared = nullptr;
    }
    if (g_activate != nullptr) {
        CloseHandle(g_activate);
        g_activate = nullptr;
    }
    if (g_mapping != nullptr) {
        CloseHandle(g_mapping);
        g_mapping = nullptr;
    }
    if (g_mutex != nullptr) {
        ReleaseMutex(g_mutex);
        CloseHandle(g_mutex);
        g_mutex = nullptr;
    }
}

/// Owns the cleanup so it happens exactly once, in reverse creation order.
struct GuardLifetime {
    ~GuardLifetime() { release_all(); }
};
GuardLifetime g_lifetime;

}  // namespace

bool claim_single_instance()
{
    g_mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (g_mutex == nullptr) {
        // Cannot even create the guard (out of handles, denied).  Starting the
        // player is more useful than refusing to, so let it run.
        return true;
    }

    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        bool told = ask_running_instance_to_raise();
        // A mutex is not a file: it disappears as soon as the last handle
        // closes, which the kernel does on process death.  So there is nothing
        // left behind by a crash -- and nothing to wait for either.  The one
        // real race is the first instance still being between "mutex created"
        // and "mapping published", so retry briefly before giving up.
        if (!told) {
            for (int attempt = 0; attempt < 20 && !told; ++attempt) {
                Sleep(25);
                told = ask_running_instance_to_raise();
            }
        }
        // We never acquired ownership (bInitialOwner only applies to the create
        // that won the race), so closing is all that is left to do.
        CloseHandle(g_mutex);
        g_mutex = nullptr;
        return false;
    }

    g_mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                   sizeof(SharedWindow), kMappingName);
    g_activate = CreateEventW(nullptr, TRUE, FALSE, kActivateEventName);
    if (g_mapping == nullptr || g_activate == nullptr) {
        // The slot is ours but the hand-off channel is not.  A second launch
        // will simply find nothing to raise and exit; running is still the
        // better outcome than refusing to start.
        return true;
    }

    g_shared = static_cast<SharedWindow*>(
        MapViewOfFile(g_mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedWindow)));
    if (g_shared == nullptr) return true;

    g_shared->pid = GetCurrentProcessId();
    g_shared->reserved = 0;
    g_shared->window.store(0, std::memory_order_release);

    g_raise_thread = std::thread(raise_thread_main);
    return true;
}

void register_main_window(void* native_handle)
{
    if (g_shared == nullptr) return;
    g_shared->window.store(
        static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(native_handle)),
        std::memory_order_release);
}

}  // namespace mp3

#else

namespace mp3 {

bool claim_single_instance()
{
    // The Windows front end is the only caller.  Other platforms get the same
    // "may run" answer; a portable implementation belongs with whichever front
    // end needs it first.
    return true;
}

void register_main_window(void*) {}

}  // namespace mp3

#endif
