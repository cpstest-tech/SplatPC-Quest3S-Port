#include "host_thread_role.h"

#if defined(_WIN32)
void rbrew_set_thread_role(RbrewThreadRole) {}
#else
#include <cstdlib>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#if defined(__ANDROID__)
#include "../android/android_performance_hint.h"
#endif

void rbrew_set_thread_role(RbrewThreadRole role) {
    static const bool enabled = [] {
        const char* v = std::getenv("RBREW_THREAD_ROLES");
        return !(v && v[0] == '0');
    }();
    if (!enabled) return;
    const pid_t tid = pid_t(syscall(SYS_gettid));
    // Android lets an app raise its own threads to THREAD_PRIORITY_URGENT_DISPLAY
    // (-8); desktop Linux usually refuses a negative nice, which is harmless.
    const int nice = role == RbrewThreadRole::Frame ? -8 : 10;
    setpriority(PRIO_PROCESS, id_t(tid), nice);
#if defined(__ANDROID__)
    if (role == RbrewThreadRole::Frame) rbrew_android::register_frame_thread(int(tid));
#endif
}
#endif
