#pragma once
#include <initializer_list>
#include <utility>

#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Map on the server which is stored as Redis hash, inspired by
 * std::unordered_map: the order of the entries is not defined.
 * @ingroup redis_collections
 */
template <typename K, typename V>
class RedisMap : public RedisKey {
 public:
  using key_type = K;
  using mapped_type = V;
  using value_type = std::pair<K, V>;
  using iterator = RedisIterator<value_type>;
  using const_iterator = iterator;

  /**
   * @brief Result of the operator[]: reads or writes the value on the server
   */
  class Reference {
   public:
    Reference(RedisMap& map, const K& field) : map(map), field(field) {}
    Reference(const Reference&) = default;
    operator V() const { return map.get(field); }
    Reference& operator=(const V& value) {
      map.set(field, value);
      return *this;
    }
    Reference& operator=(const Reference& other) { return *this = (V)other; }
    V operator++() { return map.increment(field, 1); }
    V operator--() { return map.increment(field, -1); }
    V operator+=(Delta<V> delta) { return map.increment(field, delta); }
    V operator-=(Delta<V> delta) { return map.increment(field, -delta); }

   protected:
    RedisMap& map;
    K field;
  };

  RedisMap(RedisClient& client, const RedisArg& key) : RedisKey(client, key) {}

  /// Access to a value. Reading a missing entry provides an empty value: unlike
  /// the STL it is not created
  Reference operator[](const K& field) { return Reference(*this, field); }

  /// Provides the value: empty or 0 if it does not exist or in case of an error
  V get(const K& field) const {
    V result = V();
    get(field, result);
    return result;
  }
  /// Same as get(): there are no exceptions
  V at(const K& field) const { return get(field); }
  /// @return false if there is no value or an error: result is not changed
  bool get(const K& field, V& result) const {
    return convert(client.hget(name, RedisConverter<K>::toRedis(field)), result);
  }

  /// Adds or replaces a value. @return false if there was an error
  bool set(const K& field, const V& value) {
    return !client.hset(name, RedisConverter<K>::toRedis(field), RedisConverter<V>::toRedis(value)).isError();
  }

  /// Adds or replaces multiple values, which is much faster than single calls
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool set(InputIt first, InputIt last) { return sendPairs("HSET", first, last); }
  bool set(std::initializer_list<value_type> values) {
    return set(values.begin(), values.end());
  }
  /// Same as set()
  bool insert_or_assign(const K& field, const V& value) { return set(field, value); }

  /// Replaces the complete content
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool assign(InputIt first, InputIt last) { return clear() && set(first, last); }
  RedisMap& operator=(std::initializer_list<value_type> values) {
    assign(values.begin(), values.end());
    return *this;
  }

  /// Adds a value: an existing entry is not changed
  /// @return true if it was added
  bool insert(const value_type& entry) { return emplace(entry.first, entry.second); }
  bool emplace(const K& field, const V& value) {
    return client.command("HSETNX", name, RedisConverter<K>::toRedis(field), RedisConverter<V>::toRedis(value)).toInt() > 0;
  }
  bool try_emplace(const K& field, const V& value) { return emplace(field, value); }
  /// Adds multiple values: existing entries are not changed
  /// @return false if there was an error
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool insert(InputIt first, InputIt last) { return sendPairs("HSETNX", first, last); }
  bool insert(std::initializer_list<value_type> values) {
    return insert(values.begin(), values.end());
  }

  /// Adds a number and provides the result: a missing value is handled as 0.
  /// This is executed by the server, so no update is lost
  V increment(const K& field, Delta<V> delta = 1) {
    static_assert(std::is_arithmetic<V>::value, "only supported for numbers");
    const char* cmd = std::is_floating_point<V>::value ? "HINCRBYFLOAT" : "HINCRBY";
    V result = V();
    convert(client.command(cmd, name, RedisConverter<K>::toRedis(field), delta), result);
    return result;
  }

  bool contains(const K& field) const {
    return client.hexists(name, RedisConverter<K>::toRedis(field));
  }
  /// 1 if there is an entry, otherwise 0
  size_t count(const K& field) const { return contains(field) ? 1 : 0; }
  /// Provides the entry or end(): this iterator contains only a single element
  iterator find(const K& field) const {
    V value = V();
    if (!get(field, value)) return end();
    value_type entry(field, value);
    return iterator([entry](std::vector<value_type>& page) {
      page.push_back(entry);
      return false;
    });
  }
  /// Removes an entry. @return number of removed entries
  size_t erase(const K& field) {
    return (size_t)client.hdel(name, RedisConverter<K>::toRedis(field)).toInt();
  }

  size_t size() const { return (size_t)client.hlen(name).toInt(); }
  bool empty() const { return size() == 0; }

  /// All keys of the map
  std::vector<K> keys() const { return toVector<K>(client.command("HKEYS", name)); }
  /// All values of the map
  std::vector<V> values() const { return toVector<V>(client.command("HVALS", name)); }

  /// Iterates over the pairs of key and value. Entries which are changed by
  /// others at the same time might be missing or provided twice
  iterator begin() const {
    RedisMap self(*this);
    std::string cursor = "0";
    return iterator([self, cursor](std::vector<value_type>& page) mutable {
      RedisReply reply = self.client.command("HSCAN", self.name, cursor, "COUNT", REDIS_COLLECTION_PAGE);
      const RedisReply& items = reply[1];
      page.reserve(items.size() / 2);
      for (size_t j = 0; j + 1 < items.size(); j += 2) {
        value_type entry;
        self.convert(items[j], entry.first);
        self.convert(items[j + 1], entry.second);
        page.push_back(entry);
      }
      cursor = reply[0].str();
      return reply.isArray() && cursor != "0";
    });
  }
  iterator end() const { return iterator(); }
  const_iterator cbegin() const { return begin(); }
  const_iterator cend() const { return end(); }

 protected:
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool sendPairs(const char* cmd, InputIt first, InputIt last) {
    return sendAll(first, last, [this, cmd](const InputIt& it) {
      return client.send(cmd, name, RedisConverter<K>::toRedis(it->first), RedisConverter<V>::toRedis(it->second));
    });
  }
};

}  // namespace tinyredis
