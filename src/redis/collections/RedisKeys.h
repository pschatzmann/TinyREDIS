#pragma once
#include "RedisKey.h"

namespace tinyredis {

/**
 * @brief Provides the names of all keys which match a pattern in a loop: they
 * are loaded in pages. Keys which are added or removed by others at the same
 * time might be missing or provided twice.
 * @ingroup redis_collections
 */
class RedisKeys {
 public:
  using value_type = std::string;
  using iterator = RedisIterator<std::string>;
  using const_iterator = iterator;

  /// @param client connection to the server
  /// @param pattern e.g. sensor:* where * replaces any text and ? a character
  explicit RedisKeys(RedisClient& client, const RedisArg& pattern = "*")
      : client(client), pattern(pattern.data(), pattern.size()) {}

  iterator begin() const {
    RedisClient& redis = client;
    std::string match = pattern, cursor = "0";
    return iterator([&redis, match, cursor](std::vector<std::string>& page) mutable {
      RedisReply reply = redis.command("SCAN", cursor, "MATCH", match, "COUNT", REDIS_COLLECTION_PAGE);
      for (auto& item : reply[1]) page.push_back(item.str());
      cursor = reply[0].str();
      return reply.isArray() && cursor != "0";
    });
  }
  iterator end() const { return iterator(); }

 protected:
  RedisClient& client;
  std::string pattern;
};

}  // namespace tinyredis
