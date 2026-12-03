#pragma once

namespace rbrew_android {

// Reports the game thread's frame work to ADPF (Android 13+). The calling
// thread joins the frame session.
void report_frame_work(float work_ms, float frame_ms, bool half_rate);
// Adds a thread on the frame's critical path to the same ADPF session.
void register_frame_thread(int tid);

} // namespace rbrew_android
