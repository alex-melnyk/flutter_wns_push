#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_MAIN_THREAD_DISPATCHER_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_MAIN_THREAD_DISPATCHER_H_

#include <windows.h>

#include <deque>
#include <functional>
#include <memory>
#include <mutex>

namespace flutter_wns_push {

// Runs closures on the thread that created it (the Flutter platform thread).
//
// Windows App SDK events (PushReceived, NotificationInvoked, async
// completions) arrive on thread-pool threads, but Flutter channels may only be
// used from the platform thread. Post() may be called from any thread; the
// closure runs later through a message-only window owned by the creating
// thread. After Shutdown() (or destruction) posted closures are dropped.
class MainThreadDispatcher
    : public std::enable_shared_from_this<MainThreadDispatcher> {
 public:
  static std::shared_ptr<MainThreadDispatcher> Create();

  ~MainThreadDispatcher();

  MainThreadDispatcher(const MainThreadDispatcher&) = delete;
  MainThreadDispatcher& operator=(const MainThreadDispatcher&) = delete;

  // Thread-safe.
  void Post(std::function<void()> task);

  // Must be called on the creating thread.
  void Shutdown();

 private:
  MainThreadDispatcher() = default;

  static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wparam,
                                  LPARAM lparam);
  void Drain();

  std::mutex mutex_;
  std::deque<std::function<void()>> queue_;
  HWND hwnd_ = nullptr;
};

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_MAIN_THREAD_DISPATCHER_H_
