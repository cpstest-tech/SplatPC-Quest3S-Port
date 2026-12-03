#include "android_performance_hint.h"

#include <android/performance_hint.h>
#include <dlfcn.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>

namespace rbrew_android {
namespace {

struct PerformanceHintApi {
    // The APK supports API 29. ADPF's native API was added in API 33.
    void* library = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    APerformanceHintManager* (*get_manager)() = load<decltype(get_manager)>("APerformanceHint_getManager");
    APerformanceHintSession* (*create)(APerformanceHintManager*, const int32_t*, size_t,
                                       int64_t) = load<decltype(create)>("APerformanceHint_createSession");
    int (*update)(APerformanceHintSession*,
                  int64_t) = load<decltype(update)>("APerformanceHint_updateTargetWorkDuration");
    int (*report)(APerformanceHintSession*,
                  int64_t) = load<decltype(report)>("APerformanceHint_reportActualWorkDuration");
    void (*close)(APerformanceHintSession*) = load<decltype(close)>("APerformanceHint_closeSession");

    ~PerformanceHintApi() {
        if (library) dlclose(library);
    }

private:
    template <class Function> Function load(const char* name) const {
        return library ? reinterpret_cast<Function>(dlsym(library, name)) : nullptr;
    }
};

// Every thread on the frame's critical path (game, render, Vulkan recorder)
// shares one session: ADPF then boosts and places them together. The game
// thread reports; the others only register.
constexpr size_t kMaxThreads = 8;
std::mutex s_threads_mutex;
std::array<int32_t, kMaxThreads> s_threads{};
size_t s_thread_count = 0;
std::atomic<uint32_t> s_threads_version{0};

class FrameHintSession {
public:
    explicit FrameHintSession(const PerformanceHintApi& api) : api_(api) {}
    ~FrameHintSession() { close(); }

    void report(int64_t work_ns, int64_t target_ns) {
        if (!api_.get_manager || !api_.create || !api_.update || !api_.report || !api_.close) return;
        const uint32_t version = s_threads_version.load(std::memory_order_acquire);
        if (!session_ || version != version_) {
            if (failed_ && version == version_) return;
            open(target_ns, version);
            if (!session_) return;
        }
        if (target_ns != target_ns_) {
            if (api_.update(session_, target_ns) != 0) {
                close();
                failed_ = true;
                return;
            }
            target_ns_ = target_ns;
        }
        if (api_.report(session_, work_ns) != 0) {
            close();
            failed_ = true;
        }
    }

private:
    void open(int64_t target_ns, uint32_t version) {
        close();
        version_ = version;
        failed_ = true;
        std::array<int32_t, kMaxThreads> threads{};
        size_t count = 0;
        {
            std::lock_guard lock(s_threads_mutex);
            count = s_thread_count;
            threads = s_threads;
        }
        if (!count) return;
        if (auto* manager = api_.get_manager()) {
            session_ = api_.create(manager, threads.data(), count, target_ns);
            target_ns_ = target_ns;
            failed_ = session_ == nullptr;
        }
    }
    void close() {
        if (!session_) return;
        api_.close(session_);
        session_ = nullptr;
    }

    const PerformanceHintApi& api_;
    int64_t target_ns_ = 0;
    uint32_t version_ = ~0u;
    bool failed_ = false;
    APerformanceHintSession* session_ = nullptr;
};

bool hints_enabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("RBREW_ANDROID_PERFORMANCE_HINT");
        return !(value && value[0] == '0');
    }();
    return enabled;
}

} // namespace

void register_frame_thread(int tid) {
    if (!hints_enabled()) return;
    std::lock_guard lock(s_threads_mutex);
    if (std::find(s_threads.begin(), s_threads.begin() + s_thread_count, tid) != s_threads.begin() + s_thread_count)
        return;
    if (s_thread_count == kMaxThreads) return;
    s_threads[s_thread_count++] = tid;
    s_threads_version.fetch_add(1, std::memory_order_release);
}

void report_frame_work(float work_ms, float frame_ms, bool half_rate) {
    if (!hints_enabled()) return;
    static thread_local bool registered = [] {
        register_frame_thread(int(gettid()));
        return true;
    }();
    (void)registered;
    // Skip the first frame and gaps caused by loading or a suspended surface.
    if (!(work_ms >= 0.001f && frame_ms < 250.0f)) return;
    const int64_t target_ns = 1'000'000'000 / (half_rate ? 30 : 60);
    const int64_t work_ns = static_cast<int64_t>(work_ms * 1'000'000.0);
    static const PerformanceHintApi api;
    static FrameHintSession session(api);
    session.report(work_ns, target_ns);
}

} // namespace rbrew_android
