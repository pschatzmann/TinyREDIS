#pragma once
#include <initializer_list>

#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Set on the server, inspired by std::unordered_set: each value is only
 * stored once and the order is not defined.
 * @ingroup redis_collections
 */
template <typename T>
class RedisSet : public RedisKey {
 public:
  using key_type = T;
  using value_type = T;
  using iterator = RedisIterator<T>;
  using const_iterator = iterator;

  RedisSet(RedisClient& client, const RedisArg& key) : RedisKey(client, key) {}

  /// Adds a value. @return true if it is new
  bool insert(const T& value) {
    return client.sadd(name, RedisConverter<T>::toRedis(value)).toInt() > 0;
  }
  /// Adds a value which is created with the indicated arguments
  template <typename... Args>
  bool emplace(Args&&... args) { return insert(T(std::forward<Args>(args)...)); }
  /// Adds multiple values, which is much faster than single calls
  /// @return false if there was an error
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool insert(InputIt first, InputIt last) {
    return sendAll(first, last, [this](const InputIt& it) {
      return client.send("SADD", name, RedisConverter<T>::toRedis(*it));
    });
  }
  bool insert(std::initializer_list<T> values) {
    return insert(values.begin(), values.end());
  }

  bool contains(const T& value) const {
    return client.sismember(name, RedisConverter<T>::toRedis(value));
  }
  /// 1 if the value exists, otherwise 0
  size_t count(const T& value) const { return contains(value) ? 1 : 0; }
  /// Provides the value or end(): this iterator contains only a single element
  iterator find(const T& value) const {
    if (!contains(value)) return end();
    return iterator([value](std::vector<T>& page) {
      page.push_back(value);
      return false;
    });
  }
  /// Replaces the complete content
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool assign(InputIt first, InputIt last) { return clear() && insert(first, last); }
  RedisSet& operator=(std::initializer_list<T> values) {
    assign(values.begin(), values.end());
    return *this;
  }
  /// Removes a value. @return number of removed values
  size_t erase(const T& value) {
    return (size_t)client.srem(name, RedisConverter<T>::toRedis(value)).toInt();
  }
  /// Removes any value and provides it: each value is only provided once
  /// @return false if there is no value or an error
  bool pop(T& value) { return convert(client.command("SPOP", name), value); }

  size_t size() const { return (size_t)client.scard(name).toInt(); }
  bool empty() const { return size() == 0; }

  /// Values which are in at least one of the sets
  std::vector<T> unionWith(const RedisSet& other) const { return combine("SUNION", other); }
  /// Values which are in both sets
  std::vector<T> intersection(const RedisSet& other) const { return combine("SINTER", other); }
  /// Values which are not in the other set
  std::vector<T> difference(const RedisSet& other) const { return combine("SDIFF", other); }

  /// Replaces the content: the values do not need to be transferred
  /// @return false if there was an error
  bool assignUnion(const RedisSet& a, const RedisSet& b) { return store("SUNIONSTORE", a, b); }
  bool assignIntersection(const RedisSet& a, const RedisSet& b) { return store("SINTERSTORE", a, b); }
  bool assignDifference(const RedisSet& a, const RedisSet& b) { return store("SDIFFSTORE", a, b); }

  /// Iterates over all values. Values which are changed by others at the same
  /// time might be missing or provided twice
  iterator begin() const {
    RedisSet self(*this);
    std::string cursor = "0";
    return iterator([self, cursor](std::vector<T>& page) mutable {
      RedisReply reply = self.client.command("SSCAN", self.name, cursor, "COUNT", REDIS_COLLECTION_PAGE);
      page = self.template toVector<T>(reply[1]);
      cursor = reply[0].str();
      return reply.isArray() && cursor != "0";
    });
  }
  iterator end() const { return iterator(); }
  const_iterator cbegin() const { return begin(); }
  const_iterator cend() const { return end(); }

 protected:
  std::vector<T> combine(const char* cmd, const RedisSet& other) const {
    return toVector<T>(client.command(cmd, name, other.name));
  }
  bool store(const char* cmd, const RedisSet& a, const RedisSet& b) {
    return !client.command(cmd, name, a.name, b.name).isError();
  }
};

}  // namespace tinyredis
