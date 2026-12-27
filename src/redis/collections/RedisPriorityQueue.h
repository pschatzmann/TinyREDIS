#pragma once
#include <functional>

#include "RedisSortedSet.h"

namespace tinyredis {

/**
 * @brief Queue on the server which provides the entry with the highest priority
 * first, inspired by std::priority_queue. Use std::greater<double> as second
 * parameter to start with the lowest number, e.g. if it is the time of a task.
 *
 * Each value exists only once: adding it again changes the priority.
 * @ingroup redis_collections
 */
template <typename T, typename Compare = std::less<double>>
class RedisPriorityQueue : public RedisKey {
  static_assert(std::is_same<Compare, std::less<double>>::value ||
                    std::is_same<Compare, std::greater<double>>::value,
                "use std::less<double> or std::greater<double>");

 public:
  using value_type = T;

  RedisPriorityQueue(RedisClient& client, const RedisArg& key)
      : RedisKey(client, key) {}

  /// Adds a value. @return false if there was an error
  bool push(const T& value, double priority) {
    return !client.zadd(name, priority, RedisConverter<T>::toRedis(value)).isError();
  }

  /// Same as push()
  bool emplace(const T& value, double priority) { return push(value, priority); }

  /// Removes the first entry. @return false if the queue is empty
  bool pop() {
    return client.command(isLowestFirst() ? "ZPOPMIN" : "ZPOPMAX", name).size() > 0;
  }
  /// Removes the first entry and provides its value
  /// @return false if the queue is empty or if there was an error
  bool pop(T& value) {
    double ignore;
    return pop(value, ignore);
  }
  bool pop(T& value, double& priority) {
    return result(client.command(isLowestFirst() ? "ZPOPMIN" : "ZPOPMAX", name), value, priority);
  }

  /// Provides the first entry without removing it
  /// @return false if the queue is empty or if there was an error
  bool top(T& value) const {
    double ignore;
    return top(value, ignore);
  }
  bool top(T& value, double& priority) const {
    return result(client.command(isLowestFirst() ? "ZRANGE" : "ZREVRANGE", name, 0, 0, "WITHSCORES"), value, priority);
  }

  size_t size() const { return (size_t)client.zcard(name).toInt(); }
  bool empty() const { return size() == 0; }

 protected:
  static constexpr bool isLowestFirst() {
    return std::is_same<Compare, std::greater<double>>::value;
  }
  bool result(const RedisReply& reply, T& value, double& priority) const {
    return convert(reply[0], value) && convert(reply[1], priority);
  }
};

}  // namespace tinyredis
