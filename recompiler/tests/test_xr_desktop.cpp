#include "os/gx2/vk/gx2_xr.h"

#include <cassert>
#include <cstdlib>

namespace {

void set_env_var(const char* name, const char* value) {
#if defined(_WIN32)
    _putenv_s(name, value ? value : "");
#else
    if (value)
        setenv(name, value, 1);
    else
        unsetenv(name);
#endif
}

} // namespace

int main() {
#if !defined(RBREW_OPENXR)
    static_assert(false, "RBREW_OPENXR must be enabled on desktop builds");
#endif

    set_env_var("RBREW_XR", nullptr);
    assert(!gx2xr::requested());
    assert(!gx2xr::begin());
    assert(!gx2xr::started());
    assert(!gx2xr::active());

    set_env_var("RBREW_XR", "0");
    assert(!gx2xr::requested());
    assert(!gx2xr::begin());

    set_env_var("RBREW_XR", "1");
    assert(gx2xr::requested());
    set_env_var("RBREW_OPENXR_LOADER", "/nonexistent/openxr_loader");
    assert(!gx2xr::begin());
    assert(!gx2xr::started());
    assert(!gx2xr::active());

    gx2xr::register_thread(gx2xr::ThreadKind::ApplicationMain);
    gx2xr::shutdown();
    assert(!gx2xr::active());
    return 0;
}
