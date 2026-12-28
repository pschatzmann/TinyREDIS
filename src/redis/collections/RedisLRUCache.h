#pragma once
#include <utility>

#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Cache on the server with a limited number of entries: if it is full,
 * the least recently used entry is removed. It can be shared by several devices
 * and is useful if it takes a long time to determine the values.
 *
 * The values are stored in a hash and the order in a list with the additional
 * name :lru, where the last used entry is at the beginning. The time to update
 * the order depends on the size, so use it for up to a few hundred entries.
 * @ingroup redis_collections
 */
template <typename K, typename V>
class RedisLRUCache : public RedisKey {
 public:
  using key_type = K;
  using mapped_type = V;
  using value_type = std::pair<K, V>;
  using iterator = RedisIterator<value_type>;
  using const_iterator = iterator;

  /// @param client connection to the server
  /// @param key name of the key
  /// @param capacity max number of entries
  RedisLRUCache(RedisClient& client, const RedisArg& key, size_t capacity)
      : RedisKey(client, key), maxSize(capacity > 0 ? capacity : 1) {}

  /// Max number of entries
  size_t capacity() const { return maxSize; }
  /// Number of entries
  size_t size() const { return (size_t)client.hlen(name).toInt(); }
  bool empty() const { return size() == 0; }
  /// The next new entry replaces the least recently used one
  bool full() const { return size() >= maxSize; }

  /// Provides the value and marks the entry as recently used
  /// @return false if there is no entry or an error: result is not changed
  bool get(const K& field, V& result) {
    if (!isAvailable()) return false;
    const std::string id = toText(RedisConverter<K>::toRedis(field));
    // the order is only updated if the entry still exists
    if (!client.send("WATCH", name) || !client.send("HGET", name, id)) return false;
    bool isWatched = receiveAll(1);
    if (!convert(client.receive(), result)) {
      if (isWatched) unwatch();
      return false;
    }
    if (isWatched && start() && use(id)) execute(2);
    setTransaction(false);
    return true;
  }
  /// Provides the value and marks the entry as recently used: empty or 0 if it
  /// does not exist or in case of an error
  V get(const K& field) {
    V result = V();
    get(field, result);
    return result;
  }
  /// Provides the value, but does not mark the entry as recently used
  /// @return false if there is no entry or an error: result is not changed
  bool peek(const K& field, V& result) const {
    return convert(client.hget(name, RedisConverter<K>::toRedis(field)), result);
  }

  /// Adds or replaces a value and marks the entry as recently used. If the cache
  /// is full the least recently used entry is removed: other devices do not see
  /// any intermediate state
  /// @return false if there was an error
  bool put(const K& field, const V& value) {
    if (!isAvailable()) return false;
    const std::string id = toText(RedisConverter<K>::toRedis(field));
    for (int j = 0; j < kMaxRetry; j++) {
      std::vector<std::string> oldest;
      bool isNew = false;
      if (!findOldest(id, oldest, isNew)) return false;
      if (!start()) return false;
      int count = 3;
      if (isNew) {
        // the values might have expired before the order
        if (!client.send("DEL", order())) return abort();
        count++;
      }
      if (!client.send("HSET", name, id, RedisConverter<V>::toRedis(value)) || !use(id)) return abort();
      for (auto& other : oldest) {
        if (!client.send("HDEL", name, other) || !client.send("LREM", order(), -1, other)) return abort();
        count += 2;
      }
      RedisReply reply = execute(count);
      if (reply.isArray()) return isStored(reply);
      if (reply.isError()) return false;
      // changed by another device: try again
    }
    return fail("ERR a watched key was changed");
  }

  /// Checks if there is an entry: does not mark it as recently used
  bool contains(const K& field) const {
    return client.hexists(name, RedisConverter<K>::toRedis(field));
  }

  /// Removes an entry. @return number of removed entries
  size_t erase(const K& field) {
    const std::string id = toText(RedisConverter<K>::toRedis(field));
    return (size_t)both({"HDEL", name, id}, {"LREM", order(), "1", id}).toInt();
  }

  /// Deletes all entries. @return false if there was an error
  bool clear() { return !client.command("DEL", name, order()).isError(); }

  /// All entries are deleted after the indicated number of seconds
  bool expire(uint32_t seconds) {
    const std::string time = std::to_string(seconds);
    return both({"EXPIRE", name, time}, {"EXPIRE", order(), time}).toInt() > 0;
  }

  /// The entries do not expire any more
  bool persist() {
    return both({"PERSIST", name}, {"PERSIST", order()}).toInt() > 0;
  }

  /// Renames the key: existing data with the new name is replaced
  bool rename(const RedisArg& newName) {
    std::string next(newName.data(), newName.size());
    if (both({"RENAME", name, next}, {"RENAME", order(), next + kSuffix()}).isError()) return false;
    name = next;
    return true;
  }

  /// Iterates over the pairs of key and value, starting with the most recently
  /// used entry: this does not change the order. Entries which are used or
  /// changed at the same time might be missing or provided twice
  iterator begin() const {
    RedisLRUCache self(*this);
    long start = 0;
    return iterator([self, start](std::vector<value_type>& page) mutable {
      RedisReply ids = self.client.lrange(self.order(), start, start + REDIS_COLLECTION_PAGE - 1);
      if (!ids.isArray() || ids.size() == 0) return false;
      start += REDIS_COLLECTION_PAGE;
      std::vector<RedisArg> args{"HMGET", self.name};
      for (auto& id : ids) args.push_back(id.str());
      RedisReply values = self.client.commandArgs(args.data(), args.size());
      if (!values.isArray()) return false;
      for (size_t j = 0; j < ids.size(); j++) {
        value_type entry;
        if (values[j].isNil()) continue;  // was removed in the meantime
        self.convert(ids[j], entry.first);
        self.convert(values[j], entry.second);
        page.push_back(entry);
      }
      return ids.size() == REDIS_COLLECTION_PAGE;
    });
  }
  iterator end() const { return iterator(); }
  const_iterator cbegin() const { return begin(); }
  const_iterator cend() const { return end(); }

 protected:
  size_t maxSize;

  static const char* kSuffix() { return ":lru"; }
  /// Name of the list with the order
  std::string order() const { return name + kSuffix(); }

  /// Copy of the converted key: it is needed for several commands
  static std::string toText(const RedisArg& arg) {
    return std::string(arg.data(), arg.size());
  }

  /// The result of the first request is needed for the second one
  bool isAvailable() const {
    if (isTransaction()) return fail("ERR this is not possible in a transaction");
    return isPipelineAvailable();
  }

  void unwatch() { client.command("UNWATCH"); }

  /// Starts the transaction: a new connection would not know the WATCH
  bool start() {
    setTransaction(true);
    return client.send("MULTI") || abort();
  }

  /// The connection was closed
  bool abort() {
    setTransaction(false);
    return false;
  }

  /// Ends the transaction with the indicated number of commands: provides nil if
  /// the cache was changed by others
  RedisReply execute(int count) {
    bool isSent = client.send("EXEC");
    if (isSent) receiveAll(count + 1);
    RedisReply result = client.receive();
    setTransaction(false);
    return result;
  }

  /// Moves the entry to the beginning
  bool use(const std::string& id) {
    return client.send("LREM", order(), 1, id) && client.send("LPUSH", order(), id);
  }

  /// Watches the values and determines the entries which must be removed
  /// @param id key which will be written
  /// @param oldest result: keys to remove
  /// @param isNew result: there are no values yet
  bool findOldest(const std::string& id, std::vector<std::string>& oldest, bool& isNew) {
    long from = (long)maxSize - 1;
    if (!client.send("WATCH", name) || !client.send("HEXISTS", name, id) ||
        !client.send("HLEN", name) ||
        !client.send("LRANGE", order(), from, from + REDIS_COLLECTION_PAGE - 1)) {
      return false;
    }
    RedisReply watched = client.receive();
    RedisReply exists = client.receive();
    RedisReply count = client.receive();
    RedisReply entries = client.receive();
    for (auto* reply : {&watched, &exists, &count, &entries}) {
      if (reply->isError()) {
        const std::string error = reply->str();
        unwatch();
        return fail(error.c_str());
      }
    }
    isNew = count.toInt() == 0;
    if (isNew) return true;
    bool isFound = false;
    for (auto& entry : entries) {
      if (entry.str() == id) {
        isFound = true;
      } else {
        oldest.push_back(entry.str());
      }
    }
    // replacing a value does not need any additional space
    if (exists.toInt() > 0 && !isFound && !oldest.empty()) oldest.erase(oldest.begin());
    return true;
  }

  bool isStored(const RedisReply& replies) const {
    for (auto& reply : replies) {
      if (reply.isError()) return fail(reply.c_str());
    }
    return true;
  }

  /// Executes a command for the values and one for the order in a single step
  /// @return reply of the first one
  RedisReply both(const std::vector<std::string>& first, const std::vector<std::string>& second) {
    std::vector<RedisArg> args1(first.begin(), first.end()), args2(second.begin(), second.end());
    const bool isOwn = !isTransaction();
    if (isOwn) {
      RedisReply reply = client.command("MULTI");
      if (reply.isError()) return reply;
      setTransaction(true);
    }
    RedisReply result = client.commandArgs(args1.data(), args1.size());
    client.commandArgs(args2.data(), args2.size());
    if (!isOwn) return result;
    RedisReply replies = client.command("EXEC");
    setTransaction(false);
    return replies.isArray() ? replies[0] : replies;
  }
};

}  // namespace tinyredis
