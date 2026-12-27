#pragma once
#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Buffer on the server with a limited number of entries: the oldest one
 * is at the index 0. If the buffer is full, new entries are rejected until some
 * have been removed with pop_front(). Alternatively the oldest entries can be
 * replaced, so that the buffer always contains the latest ones.
 * @ingroup redis_collections
 */
template <typename T>
class RedisRingBuffer : public RedisListBase<T> {
 public:
  /// @param client connection to the server
  /// @param key name of the key
  /// @param capacity max number of entries
  /// @param overwrite true: a full buffer replaces the oldest entries
  RedisRingBuffer(RedisClient& client, const RedisArg& key, size_t capacity,
                  bool overwrite = false)
      : RedisListBase<T>(client, key),
        maxSize(capacity > 0 ? capacity : 1),
        isOverwrite(overwrite) {}

  size_t capacity() const { return maxSize; }
  bool full() const { return this->size() >= maxSize; }

  /// Adds an entry at the end. @return false if the buffer is full or if there
  /// was an error
  bool push_back(const T& value) { return push_back(&value, &value + 1); }

  /// Adds an entry which is created with the indicated arguments
  template <typename... Args>
  bool emplace_back(Args&&... args) { return push_back(T(std::forward<Args>(args)...)); }

  /// Adds multiple entries, which is much faster than single calls
  /// @return false if there was not enough space for all entries or if there was
  /// an error
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool push_back(InputIt first, InputIt last) {
    if (!this->isPipelineAvailable()) return false;
    // adding and removing must be a single step, because the buffer might be
    // used by several devices
    const bool isOwn = !this->isTransaction();
    bool result = true;
    while (first != last && result) {
      if (isOwn && !this->client.send("MULTI")) return false;
      int count = 0;
      for (; first != last && count < REDIS_COLLECTION_PAGE; ++first, count++) {
        if (!this->client.send("RPUSH", this->name, RedisConverter<T>::toRedis(*first))) return false;
      }
      long from = isOverwrite ? -(long)maxSize : 0;
      long to = isOverwrite ? -1 : (long)maxSize - 1;
      if (!this->client.send("LTRIM", this->name, from, to)) return false;
      if (isOwn && !this->client.send("EXEC")) return false;
      result = this->receiveAll(count + (isOwn ? 2 : 1));
      if (isOwn) result = isStored(this->client.receive()) && result;
    }
    return result;
  }

  bool push_back(std::initializer_list<T> values) {
    return push_back(values.begin(), values.end());
  }

  /// Removes the oldest entry. @return false if there is no entry
  bool pop_front() {
    return this->client.lpop(this->name).type() == RedisReply::Type::Bulk;
  }
  /// Removes the oldest entry and provides its value
  /// @return false if there is no entry or an error
  bool pop_front(T& value) { return this->convert(this->client.lpop(this->name), value); }
  /// Removes the latest entry. @return false if there is no entry
  bool pop_back() {
    return this->client.rpop(this->name).type() == RedisReply::Type::Bulk;
  }
  /// Removes the latest entry and provides its value
  bool pop_back(T& value) { return this->convert(this->client.rpop(this->name), value); }

  /// Provides an entry: 0 is the oldest one. The result is empty or 0 if it does
  /// not exist
  T operator[](size_t index) const { return this->valueAt((long)index); }
  T at(size_t index) const { return this->valueAt((long)index); }
  /// @return false if there is no such entry or an error: result is not changed
  bool get(size_t index, T& result) const { return this->read((long)index, result); }
  /// Oldest entry
  T front() const { return this->valueAt(0); }
  /// Latest entry
  T back() const { return this->valueAt(-1); }

  /// Provides the latest entries: the last one is the most recent
  std::vector<T> last(size_t count) const {
    return count == 0 ? std::vector<T>() : this->range(-(long)count, -1);
  }

 protected:
  size_t maxSize;
  bool isOverwrite;

  /// Checks the replies of the transaction: the size after each RPUSH
  bool isStored(const RedisReply& replies) const {
    if (!replies.isArray()) return false;
    for (auto& reply : replies) {
      if (reply.isError()) return this->fail(reply.c_str());
      if (!isOverwrite && reply.toInt() > (int64_t)maxSize) return this->fail("ERR the buffer is full");
    }
    return true;
  }
};

}  // namespace tinyredis
