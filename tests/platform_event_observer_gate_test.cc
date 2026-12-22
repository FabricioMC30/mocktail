#include "window/platform_event_observer.h"
#include <gtest/gtest.h>

namespace mocktail::window {
namespace {
struct ObserverState { int calls = 0; bool pressed = false; };
void Observe(void* context, const platform::PlatformEvent& event) {
  auto* state = static_cast<ObserverState*>(context);
  ++state->calls;
  if (const auto* key = std::get_if<platform::KeyEvent>(&event.payload))
    state->pressed = key->pressed;
}
struct FilterState { int calls = 0; bool consume = true; };
bool Filter(void* context, const platform::PlatformEvent&) {
  auto* state = static_cast<FilterState*>(context);
  ++state->calls;
  return state->consume;
}
TEST(PlatformEventObserverGateTest, FilterConsumesBeforeRobloxObserver) {
  PlatformEventObserverGate gate;
  ObserverState observer;
  FilterState filter;
  ASSERT_TRUE(gate.Activate());
  ASSERT_TRUE(gate.Register(Observe, &observer));
  ASSERT_TRUE(gate.RegisterFilter(Filter, &filter));
  platform::PlatformEvent event;
  event.payload = platform::KeyEvent{true, false, 4, 'a', 0};
  gate.Notify(event);
  EXPECT_EQ(filter.calls, 1);
  EXPECT_EQ(observer.calls, 0);
}
TEST(PlatformEventObserverGateTest, UnclaimedEventsReachRoblox) {
  PlatformEventObserverGate gate;
  ObserverState observer;
  FilterState filter;
  filter.consume = false;
  ASSERT_TRUE(gate.Activate());
  ASSERT_TRUE(gate.Register(Observe, &observer));
  ASSERT_TRUE(gate.RegisterFilter(Filter, &filter));
  platform::PlatformEvent event;
  event.payload = platform::KeyEvent{true, false, 4, 'a', 0};
  gate.Notify(event);
  EXPECT_EQ(filter.calls, 1);
  EXPECT_EQ(observer.calls, 1);
  EXPECT_TRUE(observer.pressed);
}
TEST(PlatformEventObserverGateTest, ClearFilterPreservesRobloxObserver) {
  PlatformEventObserverGate gate;
  ObserverState observer;
  FilterState filter;
  ASSERT_TRUE(gate.Activate());
  ASSERT_TRUE(gate.Register(Observe, &observer));
  ASSERT_TRUE(gate.RegisterFilter(Filter, &filter));
  gate.ClearFilter();
  EXPECT_FALSE(gate.HasFilter());
  EXPECT_TRUE(gate.HasObserver());
  platform::PlatformEvent event;
  event.payload = platform::KeyEvent{true, false, 4, 'a', 0};
  gate.Notify(event);
  EXPECT_EQ(observer.calls, 1);
  EXPECT_EQ(filter.calls, 0);
}
TEST(PlatformEventObserverGateTest, DeactivateClearsBothCallbacks) {
  PlatformEventObserverGate gate;
  ObserverState observer;
  FilterState filter;
  ASSERT_TRUE(gate.Activate());
  ASSERT_TRUE(gate.Register(Observe, &observer));
  ASSERT_TRUE(gate.RegisterFilter(Filter, &filter));
  gate.Deactivate();
  EXPECT_FALSE(gate.HasFilter());
  EXPECT_FALSE(gate.HasObserver());
  platform::PlatformEvent event;
  event.payload = platform::KeyEvent{true, false, 4, 'a', 0};
  gate.Notify(event);
  EXPECT_EQ(observer.calls, 0);
  EXPECT_EQ(filter.calls, 0);
}
}  // namespace
}  // namespace mocktail
