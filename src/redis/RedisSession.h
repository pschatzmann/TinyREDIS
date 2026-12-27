#pragma once
#include "RedisTypes.h"
#include "RespWriter.h"

namespace tinyredis {

/// State of a connection to the RedisDatabase
/// @ingroup redis_internal
struct RedisSession {
  explicit RedisSession(RespWriter& writer) : out(writer) {}
  RedisSession(const RedisSession&) = delete;
  RedisSession& operator=(const RedisSession&) = delete;

  RespWriter& out;
  uint32_t id = 0;
  StoredString name;
  bool authenticated = false;
  /// the connection must be closed after the output has been sent
  bool close = false;

  // Transactions
  bool multi = false;
  bool multiFailed = false;   // invalid command in transaction
  bool watchChanged = false;  // a watched key has been changed
  std::vector<RedisArgs, RedisAllocator<RedisArgs>> queue;
  StoredSet watched;

  // Publish / Subscribe
  StoredSet channels;
  StoredSet patterns;

  RedisSession* next = nullptr;

  size_t subscriptions() const { return channels.size() + patterns.size(); }

  void clearTransaction() {
    multi = multiFailed = watchChanged = false;
    decltype(queue)().swap(queue);
    watched.clear();
  }

  void clear() {
    clearTransaction();
    channels.clear();
    patterns.clear();
    name.clear();
    authenticated = close = false;
  }
};

}  // namespace tinyredis
