#pragma once
#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief List on the server, inspired by std::vector. Entries can only be added
 * or removed at the end.
 * @ingroup redis_collections
 */
template <typename T>
class RedisVector : public RedisListBase<T> {
 public:
  /**
   * @brief Result of the operator[]: reads or writes the entry on the server
   */
  class Reference {
   public:
    Reference(RedisVector& vector, size_t index) : vector(vector), index(index) {}
    Reference(const Reference&) = default;
    operator T() const { return vector.get(index); }
    Reference& operator=(const T& value) {
      vector.set(index, value);
      return *this;
    }
    Reference& operator=(const Reference& other) { return *this = (T)other; }

   protected:
    RedisVector& vector;
    size_t index;
  };

  RedisVector(RedisClient& client, const RedisArg& key)
      : RedisListBase<T>(client, key) {}

  /// Access to an entry: writing is only possible for existing entries
  Reference operator[](size_t index) { return Reference(*this, index); }
  T operator[](size_t index) const { return get(index); }

  /// Provides an entry: empty or 0 if it does not exist
  T get(size_t index) const { return this->valueAt((long)index); }
  /// Same as get(): there are no exceptions
  T at(size_t index) const { return get(index); }
  /// @return false if there is no such entry or an error: result is not changed
  bool get(size_t index, T& result) const { return this->read((long)index, result); }
  /// Replaces an existing entry
  /// @return false if there is no such entry or an error
  bool set(size_t index, const T& value) {
    return !this->client.command("LSET", this->name, index, RedisConverter<T>::toRedis(value)).isError();
  }
  /// First entry
  T front() const { return this->valueAt(0); }
  /// Last entry
  T back() const { return this->valueAt(-1); }

  /// Adds an entry at the end. @return false if there was an error
  bool push_back(const T& value) {
    return !this->client.rpush(this->name, RedisConverter<T>::toRedis(value)).isError();
  }
  /// Adds multiple entries, which is much faster than single calls
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool push_back(InputIt first, InputIt last) {
    return this->pushAll("RPUSH", first, last);
  }
  bool push_back(std::initializer_list<T> values) {
    return push_back(values.begin(), values.end());
  }
  /// Adds an entry which is created with the indicated arguments
  template <typename... Args>
  bool emplace_back(Args&&... args) { return push_back(T(std::forward<Args>(args)...)); }

  /// Replaces all entries
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool assign(InputIt first, InputIt last) {
    return this->clear() && push_back(first, last);
  }

  /// Replaces all entries with copies of a value
  bool assign(size_t count, const T& value) {
    return this->clear() && resize(count, value);
  }
  RedisVector& operator=(std::initializer_list<T> values) {
    assign(values.begin(), values.end());
    return *this;
  }

  /// Changes the number of entries: removes the last ones or adds copies of the
  /// value. @return false if there was an error
  bool resize(size_t count, const T& value = T()) {
    RedisReply reply = this->client.llen(this->name);
    if (reply.type() != RedisReply::Type::Integer) return false;
    size_t actual = (size_t)reply.toInt();
    if (count == 0) return this->clear();
    if (count < actual) return this->client.ltrim(this->name, 0, (long)count - 1);
    std::vector<T> values(count - actual, value);
    return push_back(values.begin(), values.end());
  }

  /// Inserts an entry before the indicated index. Redis does not have any command
  /// for this, so it needs several requests: other devices do not see any
  /// intermediate state
  /// @return false if the index is bigger than the size or if there was an error
  bool insert(size_t index, const T& value) {
    RedisClient& redis = this->client;
    if (index == 0) return !redis.lpush(this->name, RedisConverter<T>::toRedis(value)).isError();
    if (this->isTransaction()) return this->fail("ERR this is not possible in a transaction");
    const std::string marker = this->newMarker();
    for (int j = 0; j < RedisKey::kMaxRetry; j++) {
      RedisTransaction transaction(redis);
      if (!transaction.watch(RedisArg(this->name))) return false;
      RedisReply next = redis.command("LINDEX", this->name, index);
      if (next.isError()) return false;
      bool isEnd = next.isNil();
      if (isEnd && this->size() != index) return this->fail("ERR index out of range");
      if (!transaction.begin()) return false;
      if (isEnd) {
        push_back(value);
      } else {
        // the marker identifies the position
        redis.command("LSET", this->name, index, marker);
        redis.command("LINSERT", this->name, "BEFORE", marker, RedisConverter<T>::toRedis(value));
        redis.command("LINSERT", this->name, "BEFORE", marker, next.str());
        redis.command("LREM", this->name, 1, marker);
      }
      if (transaction.commit()) return true;
      if (!transaction.isConflict()) return false;
    }
    return false;
  }

  /// Removes the entry with the indicated index. @return number of removed
  /// entries
  size_t erase(size_t index) { return erase(index, index + 1); }
  /// Removes the entries with an index >= from and < to: other devices do not see
  /// any intermediate state. @return number of removed entries
  size_t erase(size_t from, size_t to) {
    RedisClient& redis = this->client;
    if (this->isTransaction()) {
      this->fail("ERR this is not possible in a transaction");
      return 0;
    }
    size_t actual = this->size();
    if (to > actual) to = actual;
    if (from >= to) return 0;
    const std::string marker = this->newMarker();
    RedisTransaction transaction(redis);
    if (!transaction.begin()) return 0;
    for (size_t index = from; index < to;) {
      int count = 0;
      for (; index < to && count < REDIS_COLLECTION_PAGE; index++, count++) {
        if (!redis.send("LSET", this->name, index, marker)) return 0;
      }
      this->receiveAll(count);
    }
    redis.command("LREM", this->name, 0, marker);
    if (!transaction.commit()) return 0;
    const RedisReply& replies = transaction.results();
    return (size_t)replies[replies.size() - 1].toInt();
  }

  /// Removes the last entry. @return false if there is no entry
  bool pop_back() {
    return this->client.rpop(this->name).type() == RedisReply::Type::Bulk;
  }
  /// Removes the last entry and provides its value
  /// @return false if there is no entry or an error
  bool pop_back(T& value) { return this->convert(this->client.rpop(this->name), value); }

  /// Provides the entries with an index >= from and < to with a single request
  std::vector<T> slice(size_t from, size_t to) const {
    return from >= to ? std::vector<T>() : this->range((long)from, (long)to - 1);
  }

 protected:
  /// Text which is not used by any entry
  std::string newMarker() const {
    return std::string("\x01marker:") + std::to_string(micros()) + "\x01";
  }
};

}  // namespace tinyredis
