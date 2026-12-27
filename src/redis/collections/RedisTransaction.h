#pragma once
#include "../RedisClient.h"

namespace tinyredis {

/**
 * @brief Executes multiple changes in a single step: other clients never see an
 * intermediate state. All commands of the client and its collections between
 * begin() and commit() are collected by the server. They do not provide any
 * values, because they are only executed by commit().
 *
 * If you need to read some values first, call watch() for the keys before you
 * read them: commit() fails if they were changed by others in the meantime.
 *
 * The changes are discarded if the object is deleted without a commit().
 * @ingroup redis_collections
 */
class RedisTransaction {
 public:
  explicit RedisTransaction(RedisClient& client) : client(client) {}
  RedisTransaction(const RedisTransaction&) = delete;
  RedisTransaction& operator=(const RedisTransaction&) = delete;
  ~RedisTransaction() { discard(); }

  /// The transaction fails if the key is changed by others: call it before
  /// begin() and before you read the value
  bool watch(const RedisArg& key) {
    // opens the connection if necessary
    if (!client.isTransaction && !client.connected() && !client.ping()) return false;
    client.isTransaction = isWatching = true;
    return client.isOk(client.command("WATCH", key));
  }
  /// Same for the key of a collection
  template <typename Collection>
  auto watch(const Collection& collection) -> decltype(collection.lastError(), bool()) {
    return watch(RedisArg(collection.key()));
  }

  /// Starts to collect the changes. @return false if there was an error
  bool begin() {
    if (!client.isOk(client.command("MULTI"))) return false;
    client.isTransaction = isActive = true;
    return true;
  }

  /// Executes all changes in a single step
  /// @return false if nothing was executed: because of an error, a lost
  /// connection or because one of the watched keys was changed
  bool commit() {
    if (!isActive) return false;
    reply = client.command("EXEC");
    finish();
    hasConflict = reply.isNil();
    if (hasConflict) client.failure("ERR a watched key was changed");
    return reply.isArray();
  }

  /// Ends the transaction without executing the changes
  void discard() {
    if (isActive) {
      client.command("DISCARD");
    } else if (isWatching) {
      client.command("UNWATCH");
    }
    finish();
  }

  /// The commit() has failed because a watched key was changed by others: you can
  /// try it again
  bool isConflict() const { return hasConflict; }

  /// Provides the replies of all commands after the commit(): a single command
  /// can fail although the others were executed
  const RedisReply& results() const { return reply; }

 protected:
  RedisClient& client;
  RedisReply reply;
  bool isActive = false;
  bool isWatching = false;
  bool hasConflict = false;

  void finish() {
    if (isActive || isWatching) client.isTransaction = false;
    isActive = isWatching = false;
  }
};

}  // namespace tinyredis
