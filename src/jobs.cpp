// Kerosene - background jobs.
//
// ViceHook lets one plugin register several scripts; each runs as its own fiber on the game's script
// thread, ticked every frame. The UI fiber never waits; anything that needs WAIT (spawning, which waits
// for the game's async task, model loading, ground probing) is posted here and runs on the worker
// fiber, so the menu keeps drawing and responding meanwhile. Both fibers run on the same thread and
// only switch at WAIT, so the queue needs no locking.
#include "kerosene.h"

namespace jobs {
namespace {
struct Job {
    std::string label;
    std::function<void()> fn;
};
std::vector<Job> g_queue;
std::string g_current;
}  // namespace

bool post(const char* label, std::function<void()> fn) {
    if (g_queue.size() >= 32) {
        util::notify("Busy: %s is still running", i18n::tr(g_current.empty() ? "a job" : g_current.c_str()).c_str());
        return false;
    }
    g_queue.push_back({label ? label : "job", std::move(fn)});
    return true;
}

size_t queued() { return g_queue.size(); }
bool busy() { return !g_current.empty() || !g_queue.empty(); }
const char* current() { return g_current.c_str(); }

void workerMain() {
    // One worker per copy of Kerosene: a second start of this fiber (a host that runs a script twice) does nothing,
    // or every job would run twice.
    static bool started = false;
    if (started) {
        util::log("worker script started a second time in this copy: the second one stops");
        return;
    }
    started = true;
    for (;;) {
        if (!g_queue.empty()) {
            Job job = std::move(g_queue.front());
            g_queue.erase(g_queue.begin());
            g_current = job.label;
            job.fn();
            g_current.clear();
        }
        WAIT(0);
    }
}

}  // namespace jobs
