#include "ui/animation.h"

#include <dwmapi.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

#include "ui/ui_theme.h"

namespace easnap::ui {
namespace {
/// Paces every running animation by the compositor: one WM_TIMER per composed
/// frame, posted only after the window has handled the one before it. SetTimer
/// ticks about every 15.6 ms whatever the display does, so frames came out
/// doubled or missing. The thread lives while something moves.
class FrameClock {
public:
    /// Never destroyed: the thread may outlast static destruction.
    static FrameClock& Instance() {
        static FrameClock& clock = *new FrameClock;
        return clock;
    }
    /// False when the thread cannot start; the caller then uses a timer.
    [[nodiscard]] bool Start(HWND window, UINT_PTR id) {
        const std::lock_guard lock(mutex_);
        const auto found = Find(window, id);
        if (found != entries_.end()) {
            found->posted = false;
        } else {
            entries_.push_back({window, id, false});
        }
        if (running_) { return true; }
        try {
            std::thread([this] { Run(); }).detach();
        } catch (const std::system_error&) {
            entries_.clear();
            return false;
        }
        running_ = true;
        return true;
    }
    void Seen(HWND window, UINT_PTR id) {
        const std::lock_guard lock(mutex_);
        const auto found = Find(window, id);
        if (found != entries_.end()) { found->posted = false; }
    }
    void Stop(HWND window, UINT_PTR id) {
        const std::lock_guard lock(mutex_);
        const auto found = Find(window, id);
        if (found != entries_.end()) { entries_.erase(found); }
    }

private:
    struct Entry {
        HWND window;
        UINT_PTR id;
        bool posted;
    };
    std::vector<Entry>::iterator Find(HWND window, UINT_PTR id) {
        return std::find_if(entries_.begin(), entries_.end(), [&](const Entry& entry) { return entry.window == window && entry.id == id; });
    }
    /// Waits for the next composed frame. Without a composed desktop, or with
    /// the display asleep, DwmFlush fails or returns at once; frames are then
    /// kept apart by a high-resolution timer. Sleep would round the wait up to
    /// the 15.6 ms system tick and drop every other frame.
    static void WaitForFrame(double& last, HANDLE timer) {
        constexpr double kShortestFrame = 3.0, kFrameWithoutDisplay = 8.0;
        const bool composed = SUCCEEDED(::DwmFlush());
        const double passed = AnimationNow() - last;
        if (!composed || passed < kShortestFrame) {
            const double rest = kFrameWithoutDisplay - passed;
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(rest * 10'000.0);
            if (rest > 0 && timer != nullptr && ::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                ::WaitForSingleObject(timer, 100);
            } else if (rest > 0) {
                ::Sleep(static_cast<DWORD>(kFrameWithoutDisplay));
            }
        }
        last = AnimationNow();
    }
    void Run() {
        const std::unique_ptr<void, decltype(&::CloseHandle)> timer(
            ::CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS), &::CloseHandle);
        double last = AnimationNow();
        for (;;) {
            WaitForFrame(last, timer.get());
            const std::lock_guard lock(mutex_);
            std::erase_if(entries_, [](Entry& entry) {
                if (entry.posted) { return ::IsWindow(entry.window) == FALSE; }
                entry.posted = ::PostMessageW(entry.window, WM_TIMER, entry.id, 0) != FALSE;
                return !entry.posted;
            });
            if (entries_.empty()) {
                running_ = false;
                return;
            }
        }
    }
    std::mutex mutex_;
    std::vector<Entry> entries_;
    bool running_{false};
};
}  // namespace

double AnimationNow() noexcept {
    static const double frequency = [] { LARGE_INTEGER value{}; ::QueryPerformanceFrequency(&value); return static_cast<double>(value.QuadPart); }();
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    return static_cast<double>(now.QuadPart) * 1000.0 / frequency;
}
float AnimationProgress(double started, float duration) noexcept {
    const float left = 1.0f - std::clamp(static_cast<float>(AnimationNow() - started) / duration, 0.0f, 1.0f);
    return 1.0f - left * left * left;
}
void StartAnimation(HWND window, UINT_PTR timer) {
    if (!FrameClock::Instance().Start(window, timer)) { ::SetTimer(window, timer, theme::kAnimationTickMs, nullptr); }
}
void AnimationFrameSeen(HWND window, UINT_PTR timer) { FrameClock::Instance().Seen(window, timer); }
void StopAnimation(HWND window, UINT_PTR timer) {
    FrameClock::Instance().Stop(window, timer);
    ::KillTimer(window, timer);
}
} // namespace easnap::ui
