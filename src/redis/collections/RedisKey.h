#pragma once
#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <vector>

#include "RedisConverter.h"
#include "RedisTransaction.h"

namespace tinyredis {

/// Makes sure that 2 numbers are not handled as iterators
template <typename It>
using RedisIfIterator = typename std::iterator_traits<It>::iterator_category;

/**
 * @brief A key on the server: this is the base class of all collections and
 * provides the functions which are available for all types.
 *
 * The object contains only the name: copies refer to the same data.
 * @ingroup redis_collections
 */
class RedisKey {
 public:
  RedisKey(RedisClient& client, const RedisArg& key)
      : client(client), name(key.data(), key.size()) {}

  /// Name of the key
  const std::string& key() const { return name; }

  /// Checks if there is any data: empty collections do not exist
  bool exists() const { return client.exists(name); }

  /// Deletes all data. @return false if there was an error
  bool clear() { return !client.del(name).isError(); }

  /// The data is deleted after the indicated number of seconds
  bool expire(uint32_t seconds) { return client.expire(name, seconds); }

  /// Remaining time in seconds: -1 = does not expire, -2 = no data or error
  long ttl() const { return (long)client.ttl(name).toInt(-2); }

  /// The data does not expire any more
  bool persist() { return client.persist(name); }

  /// Renames the key: existing data with the new name is replaced
  bool rename(const RedisArg& newName) {
    std::string next(newName.data(), newName.size());
    if (client.command("RENAME", name, next).isError()) return false;
    name = next;
    return true;
  }

  /// Message of the last error of the client
  const char* lastError() const { return client.lastError(); }

 protected:
  RedisClient& client;
  std::string name;

  /// Increments are integers or have the type of the value
  template <typename T>
  using Delta = typename std::conditional<std::is_floating_point<T>::value, T,
                                          long long>::type;

  /// Sets the last error of the client
  bool fail(const char* text) const {
    client.failure(text);
    return false;
  }

  /// Converts the reply: returns false for errors and missing values
  template <typename T>
  bool convert(const RedisReply& reply, T& value) const {
    if (reply.isError() || reply.isNil()) return false;
    if (reply.type() == RedisReply::Type::Status) {
      return fail("ERR values are not available in a transaction");
    }
    if (RedisConverter<T>::fromRedis(reply.str(), value)) return true;
    return fail("ERR the value can not be converted");
  }

  template <typename T>
  std::vector<T> toVector(const RedisReply& reply) const {
    std::vector<T> result;
    result.reserve(reply.size());
    for (auto& item : reply) {
      T value = T();
      convert(item, value);
      result.push_back(value);
    }
    return result;
  }

  /// Reads, changes and writes a text: this is repeated if it was changed by
  /// others at the same time
  /// @param change function which gets a std::string&: false = no change
  template <typename Change>
  bool modify(Change change) {
    if (client.isTransaction) return fail("ERR this is not possible in a transaction");
    for (int j = 0; j < kMaxRetry; j++) {
      RedisTransaction transaction(client);
      if (!transaction.watch(name)) return false;
      RedisReply reply = client.get(name);
      if (reply.isError()) return false;
      std::string text = reply.str();
      if (!change(text)) return false;
      if (!transaction.begin()) return false;
      client.command("SET", name, text, "KEEPTTL");
      if (transaction.commit()) return true;
      if (!transaction.isConflict()) return false;
    }
    return false;
  }
  static constexpr int kMaxRetry = 20;

  /// The commands are collected and do not provide any values
  bool isTransaction() const { return client.isTransaction; }
  /// Prevents a new connection, because it would not know the open transaction
  void setTransaction(bool active) { client.isTransaction = active; }

  /// Pipelining is not possible if the sketch is using it already
  bool isPipelineAvailable() const {
    if (client.pending == 0) return true;
    return fail("ERR there are open replies: call receive()");
  }

  /// Provides the open replies: returns false if there was any error
  bool receiveAll(int count) const {
    bool result = true;
    for (; count > 0; count--) {
      if (client.receive().isError()) result = false;
    }
    return result;
  }

  /// Calls send(iterator) for all elements without waiting for each reply
  template <typename InputIt, typename Send>
  bool sendAll(InputIt it, InputIt last, Send send) const {
    if (!isPipelineAvailable()) return false;
    bool result = true;
    while (it != last) {
      int count = 0;
      for (; it != last && count < REDIS_COLLECTION_PAGE; ++it, count++) {
        if (!send(it)) return false;  // the connection is closed
      }
      if (!receiveAll(count)) result = false;
    }
    return result;
  }
};

/**
 * @brief Input iterator of the collections: the elements are loaded in pages, so
 * that we don't need to keep all data in RAM. The elements are copies: changing
 * them has no impact on the server.
 * @ingroup redis_collections
 */
template <typename T>
class RedisIterator {
 public:
  using iterator_category = std::input_iterator_tag;
  using value_type = T;
  using difference_type = std::ptrdiff_t;
  using pointer = const T*;
  using reference = const T&;
  /// Adds the next elements: returns false if there are no further pages
  using Loader = std::function<bool(std::vector<T>& page)>;

  /// End
  RedisIterator() = default;
  /// @param loader provides the elements
  /// @param position index of the first element
  explicit RedisIterator(Loader loader, size_t position = 0)
      : state(std::make_shared<State>()) {
    state->loader = loader;
    state->position = position;
    load();
  }

  reference operator*() const { return state->page[state->pos]; }
  pointer operator->() const { return &state->page[state->pos]; }
  RedisIterator& operator++() {
    state->position++;
    if (++state->pos >= state->page.size()) load();
    return *this;
  }

  /// Prior element: result of it++
  struct Previous {
    T value;
    const T& operator*() const { return value; }
  };
  Previous operator++(int) {
    Previous result{**this};
    ++*this;
    return result;
  }

  /// Iterators of the same collection are equal if they have the same position
  bool operator==(const RedisIterator& other) const {
    if (state == nullptr || other.state == nullptr) return state == other.state;
    return state->position == other.state->position;
  }
  bool operator!=(const RedisIterator& other) const { return !(*this == other); }

 protected:
  /// Loaded page: is shared by the copies of the iterator
  struct State {
    Loader loader;
    std::vector<T> page;
    size_t pos = 0;       // in the page
    size_t position = 0;  // in the collection
    bool hasMore = true;
  };
  std::shared_ptr<State> state;

  void load() {
    state->pos = 0;
    state->page.clear();
    while (state->page.empty() && state->hasMore) {
      state->hasMore = state->loader(state->page);
    }
    if (state->page.empty()) state.reset();
  }
};

/// Common functionality of the collections which are stored in a Redis list
/// @ingroup redis_collections
template <typename T>
class RedisListBase : public RedisKey {
 public:
  using value_type = T;
  using iterator = RedisIterator<T>;
  using const_iterator = iterator;
  using reverse_iterator = iterator;

  RedisListBase(RedisClient& client, const RedisArg& key)
      : RedisKey(client, key) {}

  size_t size() const { return (size_t)client.llen(name).toInt(); }
  bool empty() const { return size() == 0; }

  iterator begin() const {
    RedisListBase self(*this);
    long start = 0;
    return iterator([self, start](std::vector<T>& page) mutable {
      page = self.range(start, start + REDIS_COLLECTION_PAGE - 1);
      start += REDIS_COLLECTION_PAGE;
      return page.size() == REDIS_COLLECTION_PAGE;
    });
  }
  iterator end() const { return iterator(); }
  const_iterator cbegin() const { return begin(); }
  const_iterator cend() const { return end(); }
  /// Iterates backwards
  reverse_iterator rbegin() const {
    RedisListBase self(*this);
    long last = -1;
    return iterator([self, last](std::vector<T>& page) mutable {
      page = self.range(last - REDIS_COLLECTION_PAGE + 1, last);
      std::reverse(page.begin(), page.end());
      last -= REDIS_COLLECTION_PAGE;
      return page.size() == REDIS_COLLECTION_PAGE;
    });
  }
  reverse_iterator rend() const { return iterator(); }

 protected:
  /// Provides the entries from - to (inclusive): negative values start at the end
  std::vector<T> range(long from, long to) const {
    return toVector<T>(client.lrange(name, from, to));
  }

  bool read(long index, T& value) const {
    return convert(client.command("LINDEX", name, index), value);
  }

  /// Provides an entry: empty or 0 if it does not exist
  T valueAt(long index) const {
    T result = T();
    read(index, result);
    return result;
  }

  /// Adds all entries with LPUSH or RPUSH
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool pushAll(const char* cmd, InputIt first, InputIt last) {
    return sendAll(first, last, [this, cmd](const InputIt& it) {
      return client.send(cmd, name, RedisConverter<T>::toRedis(*it));
    });
  }
};

}  // namespace tinyredis
