#pragma once

#include <functional>

#include "engine/MatchingEngine.hpp"
#include "net/Protocol.hpp"

namespace Exchange::Net {
class Session {
 public:
  explicit Session(Engine::MatchingEngine& engine) : m_engine{engine} {}

  [[nodiscard]] Wire::ServerMessage handle(const Wire::NewOrder& order);

 private:
  std::reference_wrapper<Engine::MatchingEngine> m_engine;
};
}  // namespace Exchange::Net
