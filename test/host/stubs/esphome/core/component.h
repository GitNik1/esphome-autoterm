#pragma once
// Minimal ESPHome stand-ins for test/host/test_component.cpp (host build without ESPHome).
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace esphome {

template<typename T> using optional = std::optional<T>;

extern uint32_t test_millis;
inline uint32_t millis() { return test_millis; }

namespace setup_priority {
static const float DATA = 600;
}

struct Component {
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return 0; }
};

struct PollingComponent : Component {
  uint32_t update_interval = 1000;
  virtual void update() {}
  uint32_t get_update_interval() const { return update_interval; }
};

template<typename F> struct CallbackManager;
template<typename... Ts> struct CallbackManager<void(Ts...)> {
  std::vector<std::function<void(Ts...)>> callbacks;
  void add(std::function<void(Ts...)> &&cb) { callbacks.push_back(std::move(cb)); }
  void call(Ts... args) {
    for (auto &cb : callbacks) cb(args...);
  }
};

// Entity that remembers its last published state.
template<typename T> struct TestEntity {
  T state{};
  bool published = false;
  std::vector<std::function<void(T)>> callbacks;
  bool has_state() const { return published; }
  void invalidate_state() { published = false; }
  void publish_state(T s) {
    state = s;
    published = true;
    for (auto &cb : callbacks) cb(s);
  }
  void add_on_state_callback(std::function<void(T)> &&cb) { callbacks.push_back(std::move(cb)); }
};

}  // namespace esphome
