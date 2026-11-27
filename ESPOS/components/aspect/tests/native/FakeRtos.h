#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
namespace fake {
inline std::atomic<bool> failTaskCreate{false};
inline std::atomic<bool> failSemaphoreCreate{false};
inline std::atomic<std::size_t> liveTasks{0};
inline std::atomic<std::size_t> liveSemaphores{0};
inline std::atomic<std::size_t> taskCreates{0};
inline std::atomic<std::size_t> taskJoins{0};
inline std::atomic<std::size_t> staleNotifications{0};
std::uint32_t millis();
}
