#pragma once
#include <initializer_list>
#include <utility>

#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Values on the server which are sorted by a score, inspired by
 * std::multimap<double, T>: each value exists only once, but multiple values can
 * have the same score. If you use the time as score you can select the values of
 * a time range.
 * @ingroup redis_collections
 */
template <typename T>
class RedisSortedSet : public RedisKey {
 public:
  /// Score and value
  using value_type = std::pair<double, T>;
  using iterator = RedisIterator<value_type>;
  using const_iterator = iterator;
  using reverse_iterator = iterator;

  RedisSortedSet(RedisClient& client, const RedisArg& key) : RedisKey(client, key) {}

  /// Adds a value or changes the score of an existing value
  /// @return false if there was an error
  bool insert(double score, const T& value) {
    return !client.zadd(name, score, RedisConverter<T>::toRedis(value)).isError();
  }
  bool insert(const value_type& entry) { return insert(entry.first, entry.second); }
  bool emplace(double score, const T& value) { return insert(score, value); }
  /// Adds multiple pairs of score and value, which is much faster than single
  /// calls
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool insert(InputIt first, InputIt last) {
    return sendAll(first, last, [this](const InputIt& it) {
      return client.send("ZADD", name, (double)it->first, RedisConverter<T>::toRedis(it->second));
    });
  }
  bool insert(std::initializer_list<value_type> values) {
    return insert(values.begin(), values.end());
  }

  /// Provides the score. @return false if there is no such value or an error
  bool score(const T& value, double& result) const {
    return convert(client.zscore(name, RedisConverter<T>::toRedis(value)), result);
  }
  /// Changes the score and provides the result: this is executed by the server,
  /// so no update is lost
  double increment(const T& value, double delta = 1) {
    double result = 0;
    convert(client.command("ZINCRBY", name, delta, RedisConverter<T>::toRedis(value)), result);
    return result;
  }
  /// Position of the value, where 0 has the lowest score: -1 if it does not exist
  long rank(const T& value) const {
    return (long)client.command("ZRANK", name, RedisConverter<T>::toRedis(value)).toInt(-1);
  }
  bool contains(const T& value) const {
    double ignore;
    return score(value, ignore);
  }
  /// Replaces the complete content
  template <typename InputIt, typename = RedisIfIterator<InputIt>>
  bool assign(InputIt first, InputIt last) { return clear() && insert(first, last); }
  RedisSortedSet& operator=(std::initializer_list<value_type> values) {
    assign(values.begin(), values.end());
    return *this;
  }
  /// Removes a value. @return number of removed values
  size_t erase(const T& value) {
    return (size_t)client.zrem(name, RedisConverter<T>::toRedis(value)).toInt();
  }
  /// Removes all values with a score from min to max (inclusive)
  /// @return number of removed values
  size_t eraseRange(double min, double max) {
    return (size_t)client.command("ZREMRANGEBYSCORE", name, min, max).toInt();
  }

  size_t size() const { return (size_t)client.zcard(name).toInt(); }
  bool empty() const { return size() == 0; }
  /// Number of values with the indicated score
  size_t count(double score) const { return count(score, score); }
  /// Number of values with a score from min to max (inclusive)
  size_t count(double min, double max) const {
    return (size_t)client.command("ZCOUNT", name, min, max).toInt();
  }

  /// Provides the values with a score from min to max (inclusive): you can use
  /// -INFINITY and INFINITY
  std::vector<value_type> range(double min, double max, long limit = -1) const {
    return toPairs(client.command("ZRANGEBYSCORE", name, min, max, "WITHSCORES", "LIMIT", 0, limit));
  }
  /// Provides the values with the lowest scores
  std::vector<value_type> lowest(size_t count) const {
    if (count == 0) return std::vector<value_type>();
    return toPairs(client.command("ZRANGE", name, 0, (long)count - 1, "WITHSCORES"));
  }
  /// Provides the values with the highest scores, starting with the highest one
  std::vector<value_type> highest(size_t count) const {
    if (count == 0) return std::vector<value_type>();
    return toPairs(client.command("ZREVRANGE", name, 0, (long)count - 1, "WITHSCORES"));
  }

  /// Iterates over the pairs of score and value, starting with the lowest score
  iterator begin() const {
    return iteratorFrom("ZRANGE", 0);
  }
  iterator end() const { return iterator(); }
  const_iterator cbegin() const { return begin(); }
  const_iterator cend() const { return end(); }
  /// Iterates backwards, starting with the highest score
  reverse_iterator rbegin() const { return iteratorFrom("ZREVRANGE", 0); }
  reverse_iterator rend() const { return iterator(); }

  /// Provides the entry with this value and all following ones: end() if it does
  /// not exist
  iterator find(const T& value) const {
    long position = rank(value);
    return position < 0 ? end() : iteratorFrom("ZRANGE", position);
  }
  /// First entry with a score which is not less
  iterator lower_bound(double score) const { return bound("(", score); }
  /// First entry with a score which is greater
  iterator upper_bound(double score) const { return bound("", score); }
  /// Entries with the indicated score: from lower_bound() to upper_bound()
  std::pair<iterator, iterator> equal_range(double score) const {
    return std::make_pair(lower_bound(score), upper_bound(score));
  }

 protected:
  iterator iteratorFrom(const char* cmd, long start) const {
    RedisSortedSet self(*this);
    size_t position = (size_t)start;
    return iterator(
        [self, cmd, start](std::vector<value_type>& page) mutable {
          page = self.toPairs(self.client.command(cmd, self.name, start, start + REDIS_COLLECTION_PAGE - 1, "WITHSCORES"));
          start += REDIS_COLLECTION_PAGE;
          return page.size() == REDIS_COLLECTION_PAGE;
        },
        position);
  }

  /// The position is the number of entries with lower scores
  iterator bound(const char* prefix, double score) const {
    char number[RedisUtil::kNumberSize];
    std::string max(prefix);
    max.append(number, RedisUtil::formatDouble(score, number));
    return iteratorFrom("ZRANGE", (long)client.command("ZCOUNT", name, "-inf", max).toInt());
  }

  /// Converts value1, score1, value2, score2...
  std::vector<value_type> toPairs(const RedisReply& reply) const {
    std::vector<value_type> result;
    result.reserve(reply.size() / 2);
    for (size_t j = 0; j + 1 < reply.size(); j += 2) {
      value_type entry;
      convert(reply[j], entry.second);
      convert(reply[j + 1], entry.first);
      result.push_back(entry);
    }
    return result;
  }
};

}  // namespace tinyredis
