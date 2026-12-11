#include <gtest/gtest.h>

#include <windows.h>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>
#include <vector>

#include "main_thread_dispatcher.h"

namespace flutter_wns_push {
namespace test {

namespace {

// Pumps this thread's message queue until `done` is true or the timeout hits.
bool PumpUntil(const std::function<bool()>& done,
               std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!done()) {
    if (std::chrono::steady_clock::now() > deadline) {
      return false;
    }
    MSG msg;
    while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
      ::TranslateMessage(&msg);
      ::DispatchMessageW(&msg);
    }
    ::Sleep(1);
  }
  return true;
}

// Pumps for a short time, for checks that something does NOT happen.
void PumpFor(std::chrono::milliseconds duration) {
  const auto end = std::chrono::steady_clock::now() + duration;
  PumpUntil([&] { return std::chrono::steady_clock::now() >= end; },
            duration + std::chrono::seconds(1));
}

}  // namespace

TEST(MainThreadDispatcher, RunsPostedTaskOnCreatingThread) {
  auto dispatcher = MainThreadDispatcher::Create();
  const DWORD main_thread = ::GetCurrentThreadId();
  std::atomic<DWORD> ran_on{0};

  std::thread worker([&] {
    dispatcher->Post([&] { ran_on = ::GetCurrentThreadId(); });
  });
  worker.join();

  EXPECT_EQ(ran_on.load(), 0u) << "must not run before the queue is pumped";
  ASSERT_TRUE(PumpUntil([&] { return ran_on.load() != 0; }));
  EXPECT_EQ(ran_on.load(), main_thread);
}

TEST(MainThreadDispatcher, KeepsTaskOrder) {
  auto dispatcher = MainThreadDispatcher::Create();
  std::vector<int> order;
  for (int i = 0; i < 20; ++i) {
    dispatcher->Post([&order, i] { order.push_back(i); });
  }
  ASSERT_TRUE(PumpUntil([&] { return order.size() == 20; }));
  for (int i = 0; i < 20; ++i) {
    EXPECT_EQ(order[i], i);
  }
}

TEST(MainThreadDispatcher, HandlesPostsFromManyThreads) {
  auto dispatcher = MainThreadDispatcher::Create();
  int count = 0;  // Only touched on the main thread.
  std::vector<std::thread> threads;
  for (int t = 0; t < 4; ++t) {
    threads.emplace_back([&] {
      for (int i = 0; i < 50; ++i) {
        dispatcher->Post([&count] { ++count; });
      }
    });
  }
  for (auto& thread : threads) thread.join();
  ASSERT_TRUE(PumpUntil([&] { return count == 200; }));
  EXPECT_EQ(count, 200);
}

TEST(MainThreadDispatcher, TaskCanPostAnotherTask) {
  auto dispatcher = MainThreadDispatcher::Create();
  bool second_ran = false;
  dispatcher->Post([&] { dispatcher->Post([&] { second_ran = true; }); });
  ASSERT_TRUE(PumpUntil([&] { return second_ran; }));
}

TEST(MainThreadDispatcher, ShutdownDropsPendingTasks) {
  auto dispatcher = MainThreadDispatcher::Create();
  bool ran = false;
  dispatcher->Post([&] { ran = true; });
  dispatcher->Shutdown();
  PumpFor(std::chrono::milliseconds(100));
  EXPECT_FALSE(ran);
}

TEST(MainThreadDispatcher, PostAfterShutdownIsDropped) {
  auto dispatcher = MainThreadDispatcher::Create();
  dispatcher->Shutdown();
  bool ran = false;
  dispatcher->Post([&] { ran = true; });
  PumpFor(std::chrono::milliseconds(100));
  EXPECT_FALSE(ran);
}

TEST(MainThreadDispatcher, ShutdownTwiceIsSafe) {
  auto dispatcher = MainThreadDispatcher::Create();
  dispatcher->Shutdown();
  dispatcher->Shutdown();
}

TEST(MainThreadDispatcher, DestructionDropsPendingTasks) {
  bool ran = false;
  {
    auto dispatcher = MainThreadDispatcher::Create();
    dispatcher->Post([&] { ran = true; });
  }
  PumpFor(std::chrono::milliseconds(100));
  EXPECT_FALSE(ran);
}

TEST(MainThreadDispatcher, WeakPointerExpiresAfterRelease) {
  // The plugin hands callbacks a weak_ptr so late WinRT events do nothing.
  std::weak_ptr<MainThreadDispatcher> weak;
  {
    auto dispatcher = MainThreadDispatcher::Create();
    weak = dispatcher;
    EXPECT_NE(weak.lock(), nullptr);
  }
  EXPECT_EQ(weak.lock(), nullptr);
}

TEST(MainThreadDispatcher, TwoDispatchersAreIndependent) {
  auto a = MainThreadDispatcher::Create();
  auto b = MainThreadDispatcher::Create();
  int a_count = 0;
  int b_count = 0;
  a->Post([&] { ++a_count; });
  b->Post([&] { ++b_count; });
  b->Post([&] { ++b_count; });
  ASSERT_TRUE(PumpUntil([&] { return a_count == 1 && b_count == 2; }));
  a->Shutdown();
  b->Post([&] { ++b_count; });
  ASSERT_TRUE(PumpUntil([&] { return b_count == 3; }));
}

}  // namespace test
}  // namespace flutter_wns_push
