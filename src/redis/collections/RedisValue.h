#pragma once
#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Single value on the server, inspired by std::atomic: the changes with
 * ++, --, += and -= are executed by the server, so that no update is lost if
 * multiple devices are changing the value at the same time.
 * @ingroup redis_collections
 */
template <typename T>
class RedisValue : public RedisKey {
 public:
  using value_type = T;

  /// @param client connection to the server
  /// @param key name of the key
  /// @param defaultValue result if there is no value or an error
  RedisValue(RedisClient& client, const RedisArg& key, T defaultValue = T())
      : RedisKey(client, key), defaultValue(defaultValue) {}
  RedisValue(const RedisValue&) = default;

  T get() const {
    T result = T();
    return get(result) ? result : defaultValue;
  }
  /// @return false if there is no value or an error: result is not changed
  bool get(T& result) const { return convert(client.get(name), result); }
  operator T() const { return get(); }
  /// Same as get()
  T load() const { return get(); }
  /// Same as set()
  void store(const T& value) { set(value); }

  bool set(const T& value) {
    return client.set(name, RedisConverter<T>::toRedis(value));
  }
  /// Sets a value which expires
  bool set(const T& value, uint32_t seconds) {
    return client.set(name, RedisConverter<T>::toRedis(value), seconds);
  }
  /// Sets the value only if there is none
  /// @return true if the value was set
  bool setIfAbsent(const T& value) {
    return client.command("SETNX", name, RedisConverter<T>::toRedis(value)).toInt() > 0;
  }
  RedisValue& operator=(const T& value) {
    set(value);
    return *this;
  }
  /// Copies the value
  RedisValue& operator=(const RedisValue& other) { return *this = other.get(); }

  /// Sets the value and provides the prior one
  T exchange(const T& value) {
    T result = T();
    RedisReply reply = client.command("GETSET", name, RedisConverter<T>::toRedis(value));
    return convert(reply, result) ? result : defaultValue;
  }

  /// Adds a number and provides the result: a missing value is handled as 0
  T increment(Delta<T> delta = 1) {
    static_assert(std::is_arithmetic<T>::value, "only supported for numbers");
    const char* cmd = std::is_floating_point<T>::value ? "INCRBYFLOAT" : "INCRBY";
    T result = T();
    return convert(client.command(cmd, name, delta), result) ? result : defaultValue;
  }
  /// Adds a number and provides the prior value
  T fetch_add(Delta<T> delta) { return increment(delta) - delta; }
  /// Subtracts a number and provides the prior value
  T fetch_sub(Delta<T> delta) { return increment(-delta) + delta; }

  /// Sets the new value only if the actual value is the expected one
  /// @param expected is updated with the actual value if it is different
  /// @param value new value
  /// @return true if the value was set
  bool compare_exchange_strong(T& expected, const T& value) {
    T actual = expected;
    bool result = this->modify([&](std::string& text) {
      actual = defaultValue;
      if (!text.empty()) RedisConverter<T>::fromRedis(text, actual);
      if (!(actual == expected)) return false;
      RedisArg arg = RedisConverter<T>::toRedis(value);
      text.assign(arg.data(), arg.size());
      return true;
    });
    if (!result) expected = actual;
    return result;
  }
  bool compare_exchange_weak(T& expected, const T& value) {
    return compare_exchange_strong(expected, value);
  }

  T operator++() { return increment(1); }
  T operator--() { return increment(-1); }
  T operator++(int) { return increment(1) - 1; }
  T operator--(int) { return increment(-1) + 1; }
  T operator+=(Delta<T> delta) { return increment(delta); }
  T operator-=(Delta<T> delta) { return increment(-delta); }

 protected:
  T defaultValue;
};

}  // namespace tinyredis
