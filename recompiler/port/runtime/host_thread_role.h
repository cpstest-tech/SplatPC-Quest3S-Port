// host_thread_role.h - scheduling hints for the port's own host threads.
//
// Windows sets thread priorities at each site. Linux and Android had none:
// the render thread, the Vulkan recorder and the game thread competed with
// shader compilers and detile helpers on equal terms, and on Android only the
// game thread was in the ADPF frame session, so the threads doing most of the
// frame's work could stay on small cores at low clocks.
#pragma once

enum class RbrewThreadRole {
    Frame,      // on the critical path of every frame (game, render, recorder)
    Background, // warm-up and helper work that can wait
};

// Applies to the calling thread. Never fails; refused hints are ignored.
// RBREW_THREAD_ROLES=0 disables the hints.
void rbrew_set_thread_role(RbrewThreadRole role);
