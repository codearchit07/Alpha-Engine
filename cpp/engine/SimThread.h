#pragma once
// =============================================================================
// engine/SimThread.h - the simulation thread: the G# VM + the engine's logic, away from the GL thread
// =============================================================================
// Everything that is not drawing runs here: script compile / attach / Awake / Start, every script callback, physics,
// timers and tweens, the UI polling that feeds the scripts. The VM is created, used and shut down on this one thread.
// The GL thread (see app/AndroidEntry.cpp) only renders, and is never asked to run a script.
//
//   post(job)        run `job` on the simulation thread; the returned flag turns true when it has finished
//   runAndWait(job)  same, but blocks the caller until it has finished
//   setTick(fn)      the body of one simulation step. It is called with SimLock HELD, once per displayed frame (kSimHz is only the fallback pace),
//                    with the real time since the previous step (clamped to 50 ms)
//   enableTicking    ticking starts once loading has finished
//
// Jobs do NOT hold SimLock themselves: they take it (SimLock::Guard) around the parts that touch shared state, so a long
// job such as compiling the scripts never stalls the GL thread.
// =============================================================================
#include <atomic>
#include <functional>
#include <memory>

namespace SimThread {

using Job = std::function<void()>;

void start();                                                     // idempotent
void stop();                                                      // joins; pending jobs are dropped
std::shared_ptr<std::atomic<bool>> post(Job job);
void runAndWait(Job job);
void setTick(std::function<void(float)> tick);
void enableTicking(bool on);
void notifyFrame();                                               // GL thread: a frame was just swapped; the next simulation step is due (frame-locked pacing)
void resetClock();                                                // after a pause: no catch-up burst

constexpr int kSimHz = 60;                                        // simulation steps per second

} // namespace SimThread
