#pragma once
#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Queue on the server, inspired by std::queue: entries can be added and
 * removed by different devices and each entry is only provided once.
 * @ingroup redis_collections
 */
template <typename T>
class RedisQueue : public RedisListBase<T> {
 public:
  RedisQueue(RedisClient& client, const RedisArg& key)
      : RedisListBase<T>(client, key) {}

  /// Adds an entry at the end. @return false if there was an error
  bool push(const T& value) {
    return !this->client.rpush(this->name, RedisConverter<T>::toRedis(value)).isError();
  }

  /// Adds an entry which is created with the indicated arguments
  template <typename... Args>
  bool emplace(Args&&... args) { return push(T(std::forward<Args>(args)...)); }

  /// Adds multiple entries, which is much faster than single calls
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool push(InputIt first, InputIt last) {
    return this->pushAll("RPUSH", first, last);
  }

  bool push(std::initializer_list<T> values) { return push(values.begin(), values.end()); }

  /// Removes the first entry and provides its value
  /// @return false if the queue is empty or if there was an error
  bool pop(T& value) { return this->convert(this->client.lpop(this->name), value); }

  /// Removes the first entry. @return false if the queue is empty
  bool pop() {
    return this->client.lpop(this->name).type() == RedisReply::Type::Bulk;
  }

  /// Provides the first entry without removing it
  /// @return false if the queue is empty or if there was an error
  bool front(T& value) const { return this->read(0, value); }
  /// Provides the last entry without removing it
  bool back(T& value) const { return this->read(-1, value); }
};

}  // namespace tinyredis
