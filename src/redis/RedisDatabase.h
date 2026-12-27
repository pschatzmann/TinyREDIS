#pragma once
#include "RedisZSetCommands.h"

namespace tinyredis {

/**
 * @brief Database which executes the Redis commands. It does not know anything
 * about the network: the RedisServer makes it available with the Arduino
 * networking API and the RedisLocalConnection inside of your sketch.
 *
 * Without a storage all data is kept in RAM only. With a storage (e.g.
 * RedisFileStorage) the data is permanent: the RAM contains all keys and is
 * used as cache for the values.
 *
 * The class is not thread save: call everything from the same task.
 * @ingroup redis_server
 */
class RedisDatabase : public RedisZSetCommands {
 public:
  RedisDatabase() = default;
  explicit RedisDatabase(RedisStorage& permanent) { storage = &permanent; }

  /// Reads the keys from the storage: call it after the file system has been
  /// started. This is not needed if you do not use a storage.
  bool begin() {
    if (storage == nullptr) return true;
    updateTime();
    keys.clear();
    unsaved.clear();
    saveFailed = false;
    storageReady =
        storage->begin([this](const RedisRecord& rec) { addStored(rec); });
    return storageReady;
  }

  /// Switch the cache off to keep the values only in the storage: this needs
  /// less RAM, but each command must read the file
  void setCached(bool flag) { isCached = flag; }

  /// Collects the changes for the indicated time in ms before they are written:
  /// this is faster and reduces the wear, but the last changes are lost when
  /// the power fails. The default is 0: write immediately
  void setWriteDelay(uint32_t ms) { writeDelay = ms; }

  /// Writes all changes to the storage now
  bool save() {
    if (storage == nullptr || !storageReady) return false;
    updateTime();
    return saveChanges();
  }

  /// Defines the password (requirepass): empty for no authentication
  void setPassword(const char* pwd) { password = pwd == nullptr ? "" : pwd; }

  /// Defines the memory limit in bytes: if it is exceeded all commands which
  /// need additional memory are rejected with an OOM error. With a storage, the
  /// least recently used values are removed from the RAM first. 0 = unlimited
  void setMaxMemory(size_t bytes) { maxMemory = bytes; }
  size_t getMaxMemory() const { return maxMemory; }

  /// Heap which is used by all databases
  size_t usedMemory() const { return redisUsedMemory(); }

  /// Defines the current time as unix timestamp in seconds. This is only
  /// needed for TIME, EXPIREAT etc on boards which do not have any clock.
  void setTime(uint32_t unixSeconds) {
    epochOffset = (uint64_t)unixSeconds * 1000 - clock();
    hasEpoch = true;
  }

  /// Number of keys
  size_t size() const { return keys.size(); }

  /// Deletes some of the expired keys: is called by the RedisServer
  void doLoop() {
    updateTime();
    if (now - lastSweep < 100) return;
    lastSweep = now;
    auto it = keys.lower_bound(StoredKey(sweepPosition));
    for (int j = 0; j < 20 && it != keys.end(); j++) {
      if (isExpired(it->second)) {
        keyChanged(it->first.name);
        it = keys.erase(it);
        expiredKeys++;
      } else {
        ++it;
      }
    }
    sweepPosition = it == keys.end() ? 0 : it->first.hash;
    if (!unsaved.empty() && storageReady &&
        now - (saveFailed ? lastSaveAttempt : unsavedSince) >=
            (saveFailed ? kRetryTime : writeDelay)) {
      saveChanges();
    }
    freeMemory();
  }

  /// Registers a connection
  void open(RedisSession& session) {
    session.clear();
    session.id = ++lastId;
    session.next = sessions;
    sessions = &session;
    totalConnections++;
  }

  /// Unregisters a connection
  void close(RedisSession& session) {
    for (RedisSession** p = &sessions; *p != nullptr; p = &(*p)->next) {
      if (*p == &session) {
        *p = session.next;
        break;
      }
    }
    session.next = nullptr;
    session.clear();
  }

  /// Executes a command and writes the reply to the output of the session
  void execute(RedisSession& session, RedisArgs& args) {
    if (args.empty()) return;
    updateTime();
    totalCommands++;
    RespWriter& out = session.out;
    const Command* cmd = findCommand(args[0]);
    StoredString error;
    if (isMemoryFull()) freeMemory();
    if (saveFailed && now - lastSaveAttempt >= kRetryTime) saveChanges();
    if (cmd == nullptr) {
      error = unknownCommand(args);
    } else if (!isArityOk(*cmd, args.size())) {
      error = wrongArgs(cmd->name);
    } else if (!password.empty() && !session.authenticated &&
               !(cmd->flags & NoAuth)) {
      error = "NOAUTH Authentication required.";
    } else if (session.multi && (cmd->flags & NoMulti)) {
      error = "ERR Command not allowed inside a transaction";
    } else if ((cmd->flags & DenyOom) && isMemoryFull()) {
      error = "OOM command not allowed when used memory > 'maxmemory'.";
    } else if (session.subscriptions() > 0 && !(cmd->flags & PubSub)) {
      error = "ERR Can't execute '";
      error += cmd->name;
      error +=
          "': only (P|S)SUBSCRIBE / (P|S)UNSUBSCRIBE / PING / QUIT / RESET "
          "are allowed in this context";
    }
    if (error.empty() && storage != nullptr) {
      if (!storageReady && (cmd->flags & (Read | Write))) {
        error = "MISCONF The storage is not available: begin() was not successful";
      } else if (saveFailed && (cmd->flags & Write)) {
        error = errors::kNotSaved;
      }
    }
    if (!error.empty()) {
      if (session.multi) session.multiFailed = true;
      out.error(error);
      return;
    }
    if (session.multi && !(cmd->flags & Immediate)) {
      session.queue.push_back(std::move(args));
      out.status("QUEUED");
      return;
    }
    Context c{session, args, out};
    out.mark();
    call(c, *cmd);
    if (storage == nullptr) return;
    bool isWrite = (cmd->flags & Write) || cmd->handler == &RedisDatabase::cmdExec;
    if (!unsaved.empty() && writeDelay == 0 && !saveChanges() && isWrite &&
        out.rewind()) {
      out.error(errors::kNotSaved);
    }
    freeMemory();
  }

  /// Sends the message to all subscribers and provides the number of receivers
  int publish(const StoredString& channel, const StoredString& message) {
    int result = 0;
    for (RedisSession* s = sessions; s != nullptr; s = s->next) {
      if (s->channels.count(channel) > 0) {
        s->out.array(3);
        s->out.bulk("message");
        s->out.bulk(channel);
        s->out.bulk(message);
        result++;
      }
      for (const StoredString& pattern : s->patterns) {
        if (!RedisUtil::match(pattern, channel)) continue;
        s->out.array(4);
        s->out.bulk("pmessage");
        s->out.bulk(pattern);
        s->out.bulk(channel);
        s->out.bulk(message);
        result++;
      }
      if (s->subscriptions() > 0) s->out.flush();
    }
    return result;
  }

 protected:
  using Handler = void (RedisDatabase::*)(Context&);

  enum Flags : uint8_t {
    Read = 1,
    Write = 2,
    DenyOom = 4,     // needs additional memory
    NoAuth = 8,      // allowed without authentication
    PubSub = 16,     // allowed for subscribers
    Immediate = 32,  // is not queued in transactions
    NoMulti = 64,    // not allowed in transactions
    KeyOnly = 128    // does not need the current value
  };

  /// Entry of the command table: function, number of arguments, properties and
  /// the position of the keys in the arguments
  struct Command {
    const char* name;
    Handler handler;
    int8_t arity;  // number of arguments: negative values are the minimum
    uint8_t flags;
    int8_t firstKey;
    int8_t lastKey;
    int8_t step;
  };

  /// Time in ms after which we try to write to the storage again
  static constexpr uint32_t kRetryTime = 1000;

  /// Executes the function for each key of the command
  template <typename Function>
  void forEachKey(const Command& cmd, const RedisArgs& args, Function func) {
    if (cmd.firstKey == 0) return;
    int last = cmd.lastKey < 0 ? (int)args.size() + cmd.lastKey : cmd.lastKey;
    for (int j = cmd.firstKey; j <= last && j < (int)args.size();
         j += cmd.step) {
      auto it = keys.find(StoredKey(args[(size_t)j]));
      if (it != keys.end()) func(it->first, it->second);
    }
  }

  /// Executes the command: the needed values are loaded from the storage first
  void call(Context& c, const Command& cmd) {
    if (storage == nullptr) return (this->*(cmd.handler))(c);
    bool ok = true;
    // SET only needs the current value with the GET option
    if (!(cmd.flags & KeyOnly) ||
        (cmd.handler == &RedisDatabase::cmdSet && c.a.size() > 3)) {
      forEachKey(cmd, c.a, [&](const StoredKey& key, StoredValue& value) {
        if (ok && !isExpired(value) && !load(key, value)) ok = false;
      });
    }
    if (!ok) {
      return c.out.error("ERR The value could not be read from the storage");
    }
    // the arguments might be moved into the values, but not the keys
    (this->*(cmd.handler))(c);
    useCounter++;
    forEachKey(cmd, c.a, [&](const StoredKey& key, StoredValue& value) {
      value.lastUsed = useCounter;
      if (!isCached && value.isLoaded() && unsaved.count(key.name) == 0) {
        value.unload();
      }
    });
  }

  // ------------------------------------------------------ Command Table

  static const Command* commandTable(size_t& count) {
    using D = RedisDatabase;
    constexpr uint8_t W = Write, M = Write | DenyOom, R = Read;
    static const Command table[] = {
        // Connection
        {"ping", &D::cmdPing, -1, PubSub, 0, 0, 0},
        {"echo", &D::cmdEcho, 2, 0, 0, 0, 0},
        {"auth", &D::cmdAuth, -2, NoAuth, 0, 0, 0},
        {"hello", &D::cmdHello, -1, NoAuth, 0, 0, 0},
        {"select", &D::cmdSelect, 2, 0, 0, 0, 0},
        {"quit", &D::cmdQuit, -1, NoAuth | PubSub | Immediate, 0, 0, 0},
        {"reset", &D::cmdReset, 1, NoAuth | PubSub | Immediate, 0, 0, 0},
        {"client", &D::cmdClient, -2, 0, 0, 0, 0},
        // Server
        {"command", &D::cmdCommand, -1, 0, 0, 0, 0},
        {"config", &D::cmdConfig, -2, 0, 0, 0, 0},
        {"dbsize", &D::cmdDbSize, 1, R, 0, 0, 0},
        {"flushall", &D::cmdFlush, -1, W, 0, 0, 0},
        {"flushdb", &D::cmdFlush, -1, W, 0, 0, 0},
        {"info", &D::cmdInfo, -1, 0, 0, 0, 0},
        {"save", &D::cmdSave, 1, NoMulti, 0, 0, 0},
        {"time", &D::cmdTime, 1, 0, 0, 0, 0},
        // Transactions
        {"multi", &D::cmdMulti, 1, Immediate, 0, 0, 0},
        {"exec", &D::cmdExec, 1, Immediate, 0, 0, 0},
        {"discard", &D::cmdDiscard, 1, Immediate, 0, 0, 0},
        {"watch", &D::cmdWatch, -2, Immediate, 1, -1, 1},
        {"unwatch", &D::cmdUnwatch, 1, 0, 0, 0, 0},
        // Publish / Subscribe
        {"publish", &D::cmdPublish, 3, 0, 0, 0, 0},
        {"pubsub", &D::cmdPubSub, -2, 0, 0, 0, 0},
        {"subscribe", &D::cmdSubscribe, -2, PubSub | NoMulti, 0, 0, 0},
        {"psubscribe", &D::cmdSubscribe, -2, PubSub | NoMulti, 0, 0, 0},
        {"unsubscribe", &D::cmdUnsubscribe, -1, PubSub | NoMulti, 0, 0, 0},
        {"punsubscribe", &D::cmdUnsubscribe, -1, PubSub | NoMulti, 0, 0, 0},
        // Keys
        {"del", &D::cmdDel, -2, W | KeyOnly, 1, -1, 1},
        {"unlink", &D::cmdDel, -2, W | KeyOnly, 1, -1, 1},
        {"exists", &D::cmdExists, -2, R | KeyOnly, 1, -1, 1},
        {"touch", &D::cmdExists, -2, R | KeyOnly, 1, -1, 1},
        {"type", &D::cmdType, 2, R | KeyOnly, 1, 1, 1},
        {"keys", &D::cmdKeys, 2, R, 0, 0, 0},
        {"scan", &D::cmdScan, -2, R, 0, 0, 0},
        {"randomkey", &D::cmdRandomKey, 1, R, 0, 0, 0},
        {"rename", &D::cmdRename, 3, W, 1, 2, 1},
        {"renamenx", &D::cmdRename, 3, W, 1, 2, 1},
        {"copy", &D::cmdCopy, -3, M, 1, 2, 1},
        {"expire", &D::cmdExpire, -3, W | KeyOnly, 1, 1, 1},
        {"pexpire", &D::cmdExpire, -3, W | KeyOnly, 1, 1, 1},
        {"expireat", &D::cmdExpire, -3, W | KeyOnly, 1, 1, 1},
        {"pexpireat", &D::cmdExpire, -3, W | KeyOnly, 1, 1, 1},
        {"ttl", &D::cmdTtl, 2, R | KeyOnly, 1, 1, 1},
        {"pttl", &D::cmdTtl, 2, R | KeyOnly, 1, 1, 1},
        {"expiretime", &D::cmdTtl, 2, R | KeyOnly, 1, 1, 1},
        {"pexpiretime", &D::cmdTtl, 2, R | KeyOnly, 1, 1, 1},
        {"persist", &D::cmdPersist, 2, W | KeyOnly, 1, 1, 1},
        // Strings
        {"get", &D::cmdGet, 2, R, 1, 1, 1},
        {"set", &D::cmdSet, -3, M | KeyOnly, 1, 1, 1},
        {"setnx", &D::cmdSetNx, 3, M | KeyOnly, 1, 1, 1},
        {"setex", &D::cmdSetEx, 4, M | KeyOnly, 1, 1, 1},
        {"psetex", &D::cmdSetEx, 4, M | KeyOnly, 1, 1, 1},
        {"getset", &D::cmdGetSet, 3, M, 1, 1, 1},
        {"getdel", &D::cmdGetDel, 2, W, 1, 1, 1},
        {"getex", &D::cmdGetEx, -2, W, 1, 1, 1},
        {"mget", &D::cmdMGet, -2, R, 1, -1, 1},
        {"mset", &D::cmdMSet, -3, M | KeyOnly, 1, -1, 2},
        {"msetnx", &D::cmdMSet, -3, M | KeyOnly, 1, -1, 2},
        {"append", &D::cmdAppend, 3, M, 1, 1, 1},
        {"strlen", &D::cmdStrLen, 2, R, 1, 1, 1},
        {"incr", &D::cmdIncr, 2, M, 1, 1, 1},
        {"decr", &D::cmdIncr, 2, M, 1, 1, 1},
        {"incrby", &D::cmdIncr, 3, M, 1, 1, 1},
        {"decrby", &D::cmdIncr, 3, M, 1, 1, 1},
        {"incrbyfloat", &D::cmdIncrByFloat, 3, M, 1, 1, 1},
        {"getrange", &D::cmdGetRange, 4, R, 1, 1, 1},
        {"substr", &D::cmdGetRange, 4, R, 1, 1, 1},
        {"setrange", &D::cmdSetRange, 4, M, 1, 1, 1},
        {"getbit", &D::cmdGetBit, 3, R, 1, 1, 1},
        {"setbit", &D::cmdSetBit, 4, M, 1, 1, 1},
        {"bitcount", &D::cmdBitCount, -2, R, 1, 1, 1},
        // Hashes
        {"hset", &D::cmdHSet, -4, M, 1, 1, 1},
        {"hmset", &D::cmdHSet, -4, M, 1, 1, 1},
        {"hsetnx", &D::cmdHSetNx, 4, M, 1, 1, 1},
        {"hget", &D::cmdHGet, 3, R, 1, 1, 1},
        {"hmget", &D::cmdHMGet, -3, R, 1, 1, 1},
        {"hgetall", &D::cmdHGetAll, 2, R, 1, 1, 1},
        {"hkeys", &D::cmdHGetAll, 2, R, 1, 1, 1},
        {"hvals", &D::cmdHGetAll, 2, R, 1, 1, 1},
        {"hdel", &D::cmdHDel, -3, W, 1, 1, 1},
        {"hexists", &D::cmdHExists, 3, R, 1, 1, 1},
        {"hlen", &D::cmdHLen, 2, R, 1, 1, 1},
        {"hstrlen", &D::cmdHStrLen, 3, R, 1, 1, 1},
        {"hincrby", &D::cmdHIncrBy, 4, M, 1, 1, 1},
        {"hincrbyfloat", &D::cmdHIncrByFloat, 4, M, 1, 1, 1},
        {"hscan", &D::cmdHScan, -3, R, 1, 1, 1},
        // Lists
        {"lpush", &D::cmdPush, -3, M, 1, 1, 1},
        {"rpush", &D::cmdPush, -3, M, 1, 1, 1},
        {"lpushx", &D::cmdPush, -3, M, 1, 1, 1},
        {"rpushx", &D::cmdPush, -3, M, 1, 1, 1},
        {"lpop", &D::cmdPop, -2, W, 1, 1, 1},
        {"rpop", &D::cmdPop, -2, W, 1, 1, 1},
        {"llen", &D::cmdLLen, 2, R, 1, 1, 1},
        {"lrange", &D::cmdLRange, 4, R, 1, 1, 1},
        {"lindex", &D::cmdLIndex, 3, R, 1, 1, 1},
        {"lset", &D::cmdLSet, 4, M, 1, 1, 1},
        {"lrem", &D::cmdLRem, 4, W, 1, 1, 1},
        {"ltrim", &D::cmdLTrim, 4, W, 1, 1, 1},
        {"linsert", &D::cmdLInsert, 5, M, 1, 1, 1},
        {"lmove", &D::cmdLMove, 5, M, 1, 2, 1},
        {"rpoplpush", &D::cmdLMove, 3, M, 1, 2, 1},
        // Sets
        {"sadd", &D::cmdSAdd, -3, M, 1, 1, 1},
        {"srem", &D::cmdSRem, -3, W, 1, 1, 1},
        {"sismember", &D::cmdSIsMember, 3, R, 1, 1, 1},
        {"smismember", &D::cmdSMIsMember, -3, R, 1, 1, 1},
        {"smembers", &D::cmdSMembers, 2, R, 1, 1, 1},
        {"scard", &D::cmdSCard, 2, R, 1, 1, 1},
        {"spop", &D::cmdSPop, -2, W, 1, 1, 1},
        {"srandmember", &D::cmdSRandMember, -2, R, 1, 1, 1},
        {"smove", &D::cmdSMove, 4, W, 1, 2, 1},
        {"sinter", &D::cmdSetOperation, -2, R, 1, -1, 1},
        {"sunion", &D::cmdSetOperation, -2, R, 1, -1, 1},
        {"sdiff", &D::cmdSetOperation, -2, R, 1, -1, 1},
        {"sinterstore", &D::cmdSetOperation, -3, M, 1, -1, 1},
        {"sunionstore", &D::cmdSetOperation, -3, M, 1, -1, 1},
        {"sdiffstore", &D::cmdSetOperation, -3, M, 1, -1, 1},
        {"sscan", &D::cmdSScan, -3, R, 1, 1, 1},
        // Sorted Sets
        {"zadd", &D::cmdZAdd, -4, M, 1, 1, 1},
        {"zincrby", &D::cmdZIncrBy, 4, M, 1, 1, 1},
        {"zrem", &D::cmdZRem, -3, W, 1, 1, 1},
        {"zscore", &D::cmdZScore, 3, R, 1, 1, 1},
        {"zmscore", &D::cmdZMScore, -3, R, 1, 1, 1},
        {"zcard", &D::cmdZCard, 2, R, 1, 1, 1},
        {"zcount", &D::cmdZCount, 4, R, 1, 1, 1},
        {"zrank", &D::cmdZRank, 3, R, 1, 1, 1},
        {"zrevrank", &D::cmdZRank, 3, R, 1, 1, 1},
        {"zrange", &D::cmdZRange, -4, R, 1, 1, 1},
        {"zrevrange", &D::cmdZRange, -4, R, 1, 1, 1},
        {"zrangebyscore", &D::cmdZRange, -4, R, 1, 1, 1},
        {"zrevrangebyscore", &D::cmdZRange, -4, R, 1, 1, 1},
        {"zremrangebyrank", &D::cmdZRemRange, 4, W, 1, 1, 1},
        {"zremrangebyscore", &D::cmdZRemRange, 4, W, 1, 1, 1},
        {"zpopmin", &D::cmdZPop, -2, W, 1, 1, 1},
        {"zpopmax", &D::cmdZPop, -2, W, 1, 1, 1},
        {"zscan", &D::cmdZScan, -3, R, 1, 1, 1},
    };
    count = sizeof(table) / sizeof(table[0]);
    return table;
  }

  static bool isArityOk(const Command& cmd, size_t count) {
    return cmd.arity >= 0 ? count == (size_t)cmd.arity
                          : count >= (size_t)-cmd.arity;
  }

  static const Command* findCommand(const StoredString& name) {
    size_t count;
    const Command* table = commandTable(count);
    for (size_t j = 0; j < count; j++) {
      if (is(name, table[j].name)) return &table[j];
    }
    return nullptr;
  }

  // ---------------------------------------------------------- Connection

  void cmdPing(Context& c) {
    if (c.a.size() > 2) {
      c.out.error(wrongArgs("ping"));
    } else if (c.session.subscriptions() > 0) {
      c.out.array(2);
      c.out.bulk("pong");
      c.out.bulk(c.a.size() == 2 ? c.a[1] : StoredString());
    } else if (c.a.size() == 2) {
      c.out.bulk(c.a[1]);
    } else {
      c.out.status("PONG");
    }
  }

  void cmdEcho(Context& c) { c.out.bulk(c.a[1]); }

  bool login(Context& c, const StoredString& user, const StoredString& pwd) {
    // compare all characters, so that the time does not depend on the content
    uint8_t diff = pwd.size() == password.size() ? 0 : 1;
    for (size_t j = 0; j < pwd.size() && !password.empty(); j++) {
      diff |= (uint8_t)(pwd[j] ^ password[j % password.size()]);
    }
    // without password the default user accepts anything
    if (password.empty()) diff = 0;
    if (user != "default" || diff != 0) {
      c.out.error("WRONGPASS invalid username-password pair or user is disabled.");
      return false;
    }
    c.session.authenticated = true;
    return true;
  }

  void cmdAuth(Context& c) {
    if (c.a.size() > 3) return c.out.error(errors::kSyntax);
    if (c.a.size() == 2 && password.empty()) {
      return c.out.error(
          "ERR AUTH <password> called without any password configured for the "
          "default user. Are you sure your configuration is correct?");
    }
    bool hasUser = c.a.size() == 3;
    if (login(c, hasUser ? c.a[1] : StoredString("default"), c.a.back())) {
      c.out.status("OK");
    }
  }

  void cmdHello(Context& c) {
    StoredString name;
    bool hasName = false;
    if (c.a.size() > 1) {
      int64_t version;
      if (!argInt(c, c.a[1], version,
                  "ERR Protocol version is not an integer or out of range")) {
        return;
      }
      if (version != 2) {
        return c.out.error("NOPROTO unsupported protocol version");
      }
    }
    for (size_t j = 2; j < c.a.size(); j++) {
      if (is(c.a[j], "auth") && j + 2 < c.a.size()) {
        if (!login(c, c.a[j + 1], c.a[j + 2])) return;
        j += 2;
      } else if (is(c.a[j], "setname") && j + 1 < c.a.size()) {
        name = c.a[++j];
        hasName = true;
      } else {
        StoredString error("ERR Syntax error in HELLO option '");
        error += c.a[j];
        error += "'";
        return c.out.error(error);
      }
    }
    if (!password.empty() && !c.session.authenticated) {
      return c.out.error(
          "NOAUTH HELLO must be called with the client already authenticated, "
          "otherwise the HELLO <proto> AUTH <user> <pass> option can be used "
          "to authenticate the client and select the RESP protocol version at "
          "the same time");
    }
    if (hasName) c.session.name = name;
    c.out.array(14);
    c.out.bulk("server");
    c.out.bulk("redis");
    c.out.bulk("version");
    c.out.bulk(REDIS_COMPATIBLE_VERSION);
    c.out.bulk("proto");
    c.out.integer(2);
    c.out.bulk("id");
    c.out.integer(c.session.id);
    c.out.bulk("mode");
    c.out.bulk("standalone");
    c.out.bulk("role");
    c.out.bulk("master");
    c.out.bulk("modules");
    c.out.array(0);
  }

  void cmdSelect(Context& c) {
    int64_t index;
    if (!argInt(c, c.a[1], index)) return;
    if (index != 0) return c.out.error("ERR DB index is out of range");
    c.out.status("OK");
  }

  void cmdQuit(Context& c) {
    c.out.status("OK");
    c.session.close = true;
  }

  void cmdReset(Context& c) {
    c.session.clear();
    c.out.status("RESET");
  }

  void clientInfo(RedisSession& s, StoredString& result) {
    result += "id=";
    result += fromInt(s.id);
    result += " name=";
    result += s.name;
    result += " db=0 sub=";
    result += fromInt((int64_t)s.channels.size());
    result += " psub=";
    result += fromInt((int64_t)s.patterns.size());
    result += " multi=";
    result += s.multi ? fromInt((int64_t)s.queue.size()) : StoredString("-1");
    result += " resp=2\n";
  }

  void cmdClient(Context& c) {
    const StoredString& sub = c.a[1];
    if (is(sub, "id") && c.a.size() == 2) {
      c.out.integer(c.session.id);
    } else if (is(sub, "getname") && c.a.size() == 2) {
      if (c.session.name.empty()) return c.out.nil();
      c.out.bulk(c.session.name);
    } else if (is(sub, "setname") && c.a.size() == 3) {
      for (char ch : c.a[2]) {
        if (ch < '!' || ch > '~') {
          return c.out.error(
              "ERR Client names cannot contain spaces, newlines or special "
              "characters.");
        }
      }
      c.session.name = c.a[2];
      c.out.status("OK");
    } else if (is(sub, "info") && c.a.size() == 2) {
      StoredString text;
      clientInfo(c.session, text);
      c.out.bulk(text);
    } else if (is(sub, "list") && c.a.size() == 2) {
      StoredString text;
      for (RedisSession* s = sessions; s != nullptr; s = s->next) {
        clientInfo(*s, text);
      }
      c.out.bulk(text);
    } else if ((is(sub, "setinfo") && c.a.size() == 4) ||
               ((is(sub, "no-evict") || is(sub, "no-touch")) &&
                c.a.size() == 3)) {
      // sent automatically by many client libraries
      c.out.status("OK");
    } else {
      unknownSubcommand(c, "CLIENT");
    }
  }

  // -------------------------------------------------------------- Server

  void commandInfo(Context& c, const Command& cmd) {
    c.out.array(6);
    c.out.bulk(cmd.name);
    c.out.integer(cmd.arity);
    int count = 0;
    for (uint8_t flag : {Read, Write, DenyOom, NoAuth, PubSub, NoMulti}) {
      if (cmd.flags & flag) count++;
    }
    c.out.array(count);
    if (cmd.flags & Read) c.out.status("readonly");
    if (cmd.flags & Write) c.out.status("write");
    if (cmd.flags & DenyOom) c.out.status("denyoom");
    if (cmd.flags & NoAuth) c.out.status("no_auth");
    if (cmd.flags & PubSub) c.out.status("pubsub");
    if (cmd.flags & NoMulti) c.out.status("no_multi");
    c.out.integer(cmd.firstKey);
    c.out.integer(cmd.lastKey);
    c.out.integer(cmd.step);
  }

  void cmdCommand(Context& c) {
    size_t count;
    const Command* table = commandTable(count);
    if (c.a.size() == 1 || (is(c.a[1], "info") && c.a.size() == 2)) {
      c.out.array(count);
      for (size_t j = 0; j < count; j++) commandInfo(c, table[j]);
    } else if (is(c.a[1], "count") && c.a.size() == 2) {
      c.out.integer((int64_t)count);
    } else if (is(c.a[1], "list") && c.a.size() == 2) {
      c.out.array(count);
      for (size_t j = 0; j < count; j++) c.out.bulk(table[j].name);
    } else if (is(c.a[1], "info")) {
      c.out.array(c.a.size() - 2);
      for (size_t j = 2; j < c.a.size(); j++) {
        const Command* cmd = findCommand(c.a[j]);
        if (cmd == nullptr) {
          c.out.nilArray();
        } else {
          commandInfo(c, *cmd);
        }
      }
    } else if (is(c.a[1], "docs")) {
      // we do not have any documentation
      c.out.array(0);
    } else {
      unknownSubcommand(c, "COMMAND");
    }
  }

  void cmdConfig(Context& c) {
    if (is(c.a[1], "get") && c.a.size() >= 3) {
      const std::pair<const char*, StoredString> parameters[] = {
          {"appendonly", "no"},
          {"databases", "1"},
          {"maxclients", fromInt(REDIS_MAX_CLIENTS)},
          {"maxmemory", fromInt((int64_t)maxMemory)},
          {"maxmemory-policy", "noeviction"},
          {"proto-max-bulk-len", fromInt(REDIS_MAX_BULK)},
          {"requirepass", password},
          {"save", ""},
          {"timeout", fromInt(REDIS_IDLE_TIMEOUT / 1000)}};
      const size_t count = sizeof(parameters) / sizeof(parameters[0]);
      bool selected[count];
      size_t found = 0;
      for (size_t j = 0; j < count; j++) {
        selected[j] = false;
        for (size_t i = 2; i < c.a.size(); i++) {
          StoredString pattern = lower(c.a[i].c_str());
          if (RedisUtil::match(pattern, StoredString(parameters[j].first))) {
            selected[j] = true;
          }
        }
        if (selected[j]) found++;
      }
      c.out.array(found * 2);
      for (size_t j = 0; j < count; j++) {
        if (!selected[j]) continue;
        c.out.bulk(parameters[j].first);
        c.out.bulk(parameters[j].second);
      }
    } else if (is(c.a[1], "set") && c.a.size() == 4) {
      int64_t value;
      if (is(c.a[2], "requirepass")) {
        password = c.a[3];
        // the connection which defines the password stays logged in
        c.session.authenticated = true;
      } else if (is(c.a[2], "maxmemory")) {
        if (!toInt(c.a[3], value) || value < 0) {
          return c.out.error(
              "ERR CONFIG SET failed (possibly related to argument "
              "'maxmemory') - argument must be a memory value");
        }
        maxMemory = (size_t)value;
      } else {
        StoredString error("ERR Unknown option or number of arguments for "
                          "CONFIG SET - '");
        error += c.a[2];
        error += "'";
        return c.out.error(error);
      }
      c.out.status("OK");
    } else if (is(c.a[1], "resetstat") && c.a.size() == 2) {
      totalCommands = totalConnections = expiredKeys = 0;
      c.out.status("OK");
    } else {
      unknownSubcommand(c, "CONFIG");
    }
  }

  void cmdDbSize(Context& c) { c.out.integer((int64_t)keys.size()); }

  void cmdFlush(Context& c) {
    if (c.a.size() > 2 ||
        (c.a.size() == 2 && !is(c.a[1], "sync") && !is(c.a[1], "async"))) {
      return c.out.error(errors::kSyntax);
    }
    for (RedisSession* s = sessions; s != nullptr; s = s->next) {
      for (const StoredString& key : s->watched) {
        if (keys.count(StoredKey(key)) > 0) s->watchChanged = true;
      }
    }
    if (storage != nullptr) {
      for (auto& entry : keys) {
        uint16_t id = entry.second.storageId;
        // keys without id have never been saved or are still in unsaved
        if (id == 0) continue;
        if (storage->remove(entry.first, id)) {
          unsaved.erase(entry.first.name);
        } else {
          unsaved[entry.first.name] = id;
        }
      }
    }
    keys.clear();
    c.out.status("OK");
  }

  void cmdSave(Context& c) {
    if (storage == nullptr) return c.out.error("ERR There is no storage");
    if (!save()) return c.out.error(errors::kNotSaved);
    c.out.status("OK");
  }

  static void infoLine(StoredString& text, const char* name,
                       const StoredString& value) {
    text += name;
    text += ':';
    text += value;
    text += "\r\n";
  }

  void cmdInfo(Context& c) {
    StoredString text;
    auto section = [&](const char* name) {
      bool active = c.a.size() == 1;
      for (size_t j = 1; j < c.a.size(); j++) {
        active = active || is(c.a[j], name) || is(c.a[j], "all") ||
                 is(c.a[j], "default") || is(c.a[j], "everything");
      }
      if (!active) return false;
      if (!text.empty()) text += "\r\n";
      text += "# ";
      text += name;
      text += "\r\n";
      return true;
    };
    if (section("Server")) {
      infoLine(text, "redis_version", REDIS_COMPATIBLE_VERSION);
      infoLine(text, "redis_mode", "standalone");
      infoLine(text, "tinyredis_version", TINYREDIS_VERSION);
      infoLine(text, "uptime_in_seconds", fromInt((int64_t)(now / 1000)));
    }
    if (section("Clients")) {
      int64_t count = 0;
      for (RedisSession* s = sessions; s != nullptr; s = s->next) count++;
      infoLine(text, "connected_clients", fromInt(count));
      infoLine(text, "maxclients", fromInt(REDIS_MAX_CLIENTS));
    }
    if (section("Memory")) {
      infoLine(text, "used_memory", fromInt((int64_t)redisUsedMemory()));
      infoLine(text, "maxmemory", fromInt((int64_t)maxMemory));
      infoLine(text, "maxmemory_policy", "noeviction");
    }
    if (section("Persistence")) {
      infoLine(text, "loading", "0");
      infoLine(text, "storage", storage == nullptr ? "no" : "yes");
      infoLine(text, "rdb_changes_since_last_save",
               fromInt((int64_t)unsaved.size()));
      infoLine(text, "rdb_last_bgsave_status", saveFailed ? "err" : "ok");
    }
    if (section("Stats")) {
      infoLine(text, "total_connections_received", fromInt(totalConnections));
      infoLine(text, "total_commands_processed", fromInt(totalCommands));
      infoLine(text, "expired_keys", fromInt(expiredKeys));
    }
    if (section("Replication")) {
      infoLine(text, "role", "master");
      infoLine(text, "connected_slaves", "0");
    }
    if (section("Keyspace") && !keys.empty()) {
      int64_t expires = 0;
      for (auto& entry : keys) {
        if (entry.second.expires != 0) expires++;
      }
      StoredString info("keys=");
      info += fromInt((int64_t)keys.size());
      info += ",expires=";
      info += fromInt(expires);
      infoLine(text, "db0", info);
    }
    c.out.bulk(text);
  }

  void cmdTime(Context& c) {
    uint64_t ms = unixTime();
    if (ms == 0) ms = now;
    c.out.array(2);
    c.out.bulkInt((int64_t)(ms / 1000));
    c.out.bulkInt((int64_t)(ms % 1000) * 1000);
  }

  // -------------------------------------------------------- Transactions

  void cmdMulti(Context& c) {
    if (c.session.multi) {
      return c.out.error("ERR MULTI calls can not be nested");
    }
    c.session.multi = true;
    c.out.status("OK");
  }

  void cmdDiscard(Context& c) {
    if (!c.session.multi) return c.out.error("ERR DISCARD without MULTI");
    c.session.clearTransaction();
    c.out.status("OK");
  }

  void cmdExec(Context& c) {
    RedisSession& s = c.session;
    if (!s.multi) return c.out.error("ERR EXEC without MULTI");
    // this marks the transaction as changed if a watched key has expired
    StoredSet watched = s.watched;
    for (const StoredString& key : watched) find(key);
    bool failed = s.multiFailed;
    bool changed = s.watchChanged;
    decltype(s.queue) queue;
    queue.swap(s.queue);
    s.clearTransaction();
    if (failed) {
      return c.out.error(
          "EXECABORT Transaction discarded because of previous errors.");
    }
    if (changed) return c.out.nilArray();
    c.out.array(queue.size());
    for (RedisArgs& args : queue) {
      Context sub{s, args, c.out};
      call(sub, *findCommand(args[0]));
    }
  }

  void cmdWatch(Context& c) {
    if (c.session.multi) {
      return c.out.error("ERR WATCH inside MULTI is not allowed");
    }
    for (size_t j = 1; j < c.a.size(); j++) {
      find(c.a[j]);  // removes the key if it is expired
      c.session.watched.insert(c.a[j]);
    }
    c.out.status("OK");
  }

  void cmdUnwatch(Context& c) {
    c.session.watched.clear();
    c.session.watchChanged = false;
    c.out.status("OK");
  }

  // ------------------------------------------------- Publish / Subscribe

  void cmdPublish(Context& c) { c.out.integer(publish(c.a[1], c.a[2])); }

  void subscriptionReply(Context& c, const char* kind, const StoredString* name) {
    c.out.array(3);
    c.out.bulk(kind);
    if (name == nullptr) {
      c.out.nil();
    } else {
      c.out.bulk(*name);
    }
    c.out.integer((int64_t)c.session.subscriptions());
  }

  void cmdSubscribe(Context& c) {
    bool isPattern = is(c.a[0], "psubscribe");
    StoredSet& target = isPattern ? c.session.patterns : c.session.channels;
    for (size_t j = 1; j < c.a.size(); j++) {
      target.insert(c.a[j]);
      subscriptionReply(c, isPattern ? "psubscribe" : "subscribe", &c.a[j]);
    }
  }

  void cmdUnsubscribe(Context& c) {
    bool isPattern = is(c.a[0], "punsubscribe");
    const char* kind = isPattern ? "punsubscribe" : "unsubscribe";
    StoredSet& target = isPattern ? c.session.patterns : c.session.channels;
    if (c.a.size() > 1) {
      for (size_t j = 1; j < c.a.size(); j++) {
        target.erase(c.a[j]);
        subscriptionReply(c, kind, &c.a[j]);
      }
    } else if (target.empty()) {
      subscriptionReply(c, kind, nullptr);
    } else {
      while (!target.empty()) {
        StoredString name = *target.begin();
        target.erase(target.begin());
        subscriptionReply(c, kind, &name);
      }
    }
  }

  void cmdPubSub(Context& c) {
    if (is(c.a[1], "channels") && c.a.size() <= 3) {
      StoredSet result;
      for (RedisSession* s = sessions; s != nullptr; s = s->next) {
        for (const StoredString& channel : s->channels) {
          if (c.a.size() == 2 || RedisUtil::match(c.a[2], channel)) {
            result.insert(channel);
          }
        }
      }
      writeAll(c, result);
    } else if (is(c.a[1], "numsub")) {
      c.out.array((c.a.size() - 2) * 2);
      for (size_t j = 2; j < c.a.size(); j++) {
        int64_t count = 0;
        for (RedisSession* s = sessions; s != nullptr; s = s->next) {
          count += (int64_t)s->channels.count(c.a[j]);
        }
        c.out.bulk(c.a[j]);
        c.out.integer(count);
      }
    } else if (is(c.a[1], "numpat") && c.a.size() == 2) {
      StoredSet result;
      for (RedisSession* s = sessions; s != nullptr; s = s->next) {
        result.insert(s->patterns.begin(), s->patterns.end());
      }
      c.out.integer((int64_t)result.size());
    } else {
      unknownSubcommand(c, "PUBSUB");
    }
  }

};

}  // namespace tinyredis
