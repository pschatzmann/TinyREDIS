#pragma once
#include "RedisVector.h"

namespace tinyredis {

/**
 * @brief List on the server, inspired by std::deque: like the RedisVector, but
 * entries can also be added or removed at the beginning.
 * @ingroup redis_collections
 */
template <typename T>
class RedisDeque : public RedisVector<T> {
 public:
  RedisDeque(RedisClient& client, const RedisArg& key)
      : RedisVector<T>(client, key) {}

  /// Adds an entry at the beginning. @return false if there was an error
  bool push_front(const T& value) {
    return !this->client.lpush(this->name, RedisConverter<T>::toRedis(value)).isError();
  }

  /// Adds multiple entries: the last one will be the first entry
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool push_front(InputIt first, InputIt last) {
    return this->pushAll("LPUSH", first, last);
  }
  /// Adds an entry which is created with the indicated arguments
  template <typename... Args>
  bool emplace_front(Args&&... args) { return push_front(T(std::forward<Args>(args)...)); }
  RedisDeque& operator=(std::initializer_list<T> values) {
    this->assign(values.begin(), values.end());
    return *this;
  }

  /// Removes the first entry. @return false if there is no entry
  bool pop_front() {
    return this->client.lpop(this->name).type() == RedisReply::Type::Bulk;
  }
  /// Removes the first entry and provides its value
  /// @return false if there is no entry or an error
  bool pop_front(T& value) { return this->convert(this->client.lpop(this->name), value); }
};

}  // namespace tinyredis
