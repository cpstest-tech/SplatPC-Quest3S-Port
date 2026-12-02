#include "android_performance_hint.h"

#include <android/performance_hint.h>
#include <dlfcn.h>
#include <unistd.h>

#include <cstdint>
#include <cstdlib>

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

class FrameHintSession {
public:
    FrameHintSession(const PerformanceHintApi& api, int64_t target_ns) : api_(api), target_ns_(target_ns) {
        if (!api_.get_manager || !api_.create || !api_.update || !api_.report || !api_.close) return;
        if (auto* manager = api_.get_manager()) {
            const int32_t tid = gettid();
            session_ = api_.create(manager, &tid, 1, target_ns_);
        }
    }

    ~FrameHintSession() { close(); }

    void report(int64_t work_ns, int64_t target_ns) {
        if (!session_) return;
        if (target_ns != target_ns_) {
            if (api_.update(session_, target_ns) != 0) {
                close();
                return;
            }
            target_ns_ = target_ns;
        }
        if (api_.report(session_, work_ns) != 0) close();
    }

private:
    void close() {
        if (!session_) return;
        api_.close(session_);
        session_ = nullptr;
    }

    const PerformanceHintApi& api_;
    int64_t target_ns_;
    APerformanceHintSession* session_ = nullptr;
};

} // namespace

void report_frame_work(float work_ms, float frame_ms, bool half_rate) {
    static const bool enabled = [] {
        const char* value = std::getenv("RBREW_ANDROID_PERFORMANCE_HINT");
        return !(value && value[0] == '0');
    }();
    // Skip the first frame and gaps caused by loading or a suspended surface.
    if (!enabled || !(work_ms >= 0.001f && frame_ms < 250.0f)) return;
    const int64_t target_ns = 1'000'000'000 / (half_rate ? 30 : 60);
    const int64_t work_ns = static_cast<int64_t>(work_ms * 1'000'000.0);
    static const PerformanceHintApi api;
    thread_local FrameHintSession session(api, target_ns);
    session.report(work_ns, target_ns);
}

} // namespace rbrew_android
