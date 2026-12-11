#include "main_thread_dispatcher.h"

namespace flutter_wns_push {

namespace {

constexpr wchar_t kWindowClassName[] = L"FlutterWnsPushDispatcherWindow";
constexpr UINT kDrainMessage = WM_APP + 0x57;

HINSTANCE CurrentModule() {
  HMODULE module = nullptr;
  ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&CurrentModule), &module);
  return module;
}

}  // namespace

std::shared_ptr<MainThreadDispatcher> MainThreadDispatcher::Create() {
  auto dispatcher =
      std::shared_ptr<MainThreadDispatcher>(new MainThreadDispatcher());

  HINSTANCE instance = CurrentModule();
  WNDCLASSEXW window_class{};
  window_class.cbSize = sizeof(window_class);
  window_class.lpfnWndProc = &MainThreadDispatcher::WndProc;
  window_class.hInstance = instance;
  window_class.lpszClassName = kWindowClassName;
  // Fails harmlessly with ERROR_CLASS_ALREADY_EXISTS on later calls.
  ::RegisterClassExW(&window_class);

  dispatcher->hwnd_ =
      ::CreateWindowExW(0, kWindowClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                        nullptr, instance, nullptr);
  if (dispatcher->hwnd_) {
    ::SetWindowLongPtrW(dispatcher->hwnd_, GWLP_USERDATA,
                        reinterpret_cast<LONG_PTR>(dispatcher.get()));
  }
  return dispatcher;
}

MainThreadDispatcher::~MainThreadDispatcher() { Shutdown(); }

void MainThreadDispatcher::Post(std::function<void()> task) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!hwnd_) {
    return;
  }
  const bool was_empty = queue_.empty();
  queue_.push_back(std::move(task));
  if (was_empty) {
    ::PostMessageW(hwnd_, kDrainMessage, 0, 0);
  }
}

void MainThreadDispatcher::Shutdown() {
  HWND hwnd = nullptr;
  std::deque<std::function<void()>> dropped;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    hwnd = hwnd_;
    hwnd_ = nullptr;
    dropped.swap(queue_);
  }
  if (hwnd) {
    ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    ::DestroyWindow(hwnd);
  }
}

void MainThreadDispatcher::Drain() {
  std::deque<std::function<void()>> tasks;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    tasks.swap(queue_);
  }
  for (auto& task : tasks) {
    task();
  }
}

LRESULT CALLBACK MainThreadDispatcher::WndProc(HWND hwnd, UINT message,
                                               WPARAM wparam, LPARAM lparam) {
  if (message == kDrainMessage) {
    auto* self = reinterpret_cast<MainThreadDispatcher*>(
        ::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) {
      // Keep the dispatcher alive while its tasks run.
      auto keep_alive = self->shared_from_this();
      keep_alive->Drain();
    }
    return 0;
  }
  return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace flutter_wns_push
