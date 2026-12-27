#pragma once
#include <functional>
#include <map>

#include "RedisReply.h"
#include "RespWriter.h"

namespace tinyredis {

/// Argument of a command: refers to a text or contains a converted number
/// @ingroup redis_client
class RedisArg {
 public:
  /// Text which ends with 0
  RedisArg(const char* text) : ptr(text), len(strlen(text)) {}
  /// Arduino text
  RedisArg(const String& text) : ptr(text.c_str()), len(text.length()) {}
  /// Text of the C++ standard library: might contain binary data
  RedisArg(const std::string& text) : ptr(text.data()), len(text.size()) {}
  /// Binary data
  RedisArg(const uint8_t* data, size_t size) : ptr((const char*)data), len(size) {}
  /// Integer
  RedisArg(int v) { setInt(v); }
  /// Integer
  RedisArg(long v) { setInt(v); }
  /// Integer with 64 bits
  RedisArg(long long v) { setInt(v); }
  /// Unsigned integer
  RedisArg(unsigned v) { setInt(v); }
  /// Unsigned integer
  RedisArg(unsigned long v) { setInt((int64_t)v); }
  /// Unsigned integer with 64 bits
  RedisArg(unsigned long long v) { setInt((int64_t)v); }
  /// Floating point number
  RedisArg(float v) { len = RedisUtil::formatFloat(v, number); }
  /// Floating point number with double precision
  RedisArg(double v) { len = RedisUtil::formatDouble(v, number); }

  /// Content of the argument: it does not need to end with 0
  const char* data() const { return ptr == nullptr ? number : ptr; }
  /// Number of bytes
  size_t size() const { return len; }

 protected:
  const char* ptr = nullptr;
  size_t len = 0;
  char number[RedisUtil::kNumberSize];

  void setInt(int64_t v) { len = RedisUtil::formatInt(v, number); }
};

/**
 * @brief Client for any Redis server. The network is defined by the Client
 * object that you pass in the constructor: e.g. a WiFiClient, WiFiClientSecure,
 * EthernetClient or RedisLocalConnection.
 *
 * The connection is automatically opened again when it was lost. Commands are
 * never repeated: if the connection breaks while a command is executed, you get
 * an error.
 * @ingroup redis_client
 */
class RedisClient {
 public:
  /// Channel and message
  using MessageCallback =
      std::function<void(const std::string& channel, const std::string& msg)>;

  /// Defines the network client which is used for the connection
  explicit RedisClient(Client& client) : client(client), writer(client) {}
  /// Can not be copied, because the connection can not be shared
  RedisClient(const RedisClient&) = delete;
  /// Can not be assigned
  RedisClient& operator=(const RedisClient&) = delete;

  /// Defines the login information: call it before begin()
  void setPassword(const char* pwd, const char* userName = "") {
    password = pwd;
    user = userName;
  }

  /// Defines how long we wait for a reply
  void setTimeout(uint32_t ms) { timeout = ms; }

  /// Connects to the server
  bool begin(const char* hostName, uint16_t portNo = REDIS_PORT) {
    host = hostName;
    port = portNo;
    return connect();
  }

  /// Connects to the server with the indicated IP address
  bool begin(IPAddress address, uint16_t portNo = REDIS_PORT) {
    host.clear();
    ip = address;
    port = portNo;
    return connect();
  }

  /// Closes the connection
  void end() {
    disconnect();
    port = 0;
  }

  /// Checks if the connection is open
  bool connected() { return isOpen && client.connected(); }

  /// Message of the last error
  const char* lastError() const { return errorText.c_str(); }

  /// Executes any command and provides the reply: e.g. command("SET", "a", 1)
  template <typename... Args>
  RedisReply command(const Args&... args) {
    const RedisArg list[] = {RedisArg(args)...};
    return commandArgs(list, sizeof...(Args));
  }

  /// Executes any command where the arguments are determined at runtime
  RedisReply commandArgs(const RedisArg* args, size_t count) {
    if (pending > 0) return failure("ERR there are open replies: call receive()");
    if (!sendArgs(args, count)) return RedisReply(RedisReply::Type::Error, errorText);
    return receive();
  }

  /// Pipelining: sends a command w/o waiting for the reply. You must call
  /// receive() for each command
  template <typename... Args>
  bool send(const Args&... args) {
    const RedisArg list[] = {RedisArg(args)...};
    return sendArgs(list, sizeof...(Args));
  }

  /// Pipelining: provides the reply of the next command
  RedisReply receive() {
    if (pending == 0) return failure("ERR there is no open reply");
    RedisReply result;
    do {
      flushOutput();
      budget = REDIS_MAX_REPLY;
      if (!isOpen || !read(result, 0)) {
        return RedisReply(RedisReply::Type::Error, errorText);
      }
    } while (isMessage(result));  // e.g. a message instead of a confirmation
    pending--;
    if (result.isError()) errorText = result.str();
    return result;
  }

  // ------------------------------------------------- Connection, Server
  /// Checks if the server is answering
  bool ping() { return isStatus(command("PING"), "PONG"); }
  /// Provides information about the server as text
  RedisReply info(const char* section = "default") { return command("INFO", section); }
  /// Number of keys
  RedisReply dbSize() { return command("DBSIZE"); }
  /// Deletes all keys
  bool flushDb() { return isOk(command("FLUSHDB")); }
  /// Name of this connection: is shown by CLIENT LIST
  bool setName(const RedisArg& name) { return isOk(command("CLIENT", "SETNAME", name)); }
  /// Unix time of the server in seconds: 0 if it is not available
  int64_t time() { return command("TIME")[0].toInt(); }
  /// Writes all open changes to the storage of the server
  bool save() { return isOk(command("SAVE")); }

  // --------------------------------------------------------------- Keys
  /// Deletes a key: the reply is the number of deleted keys
  RedisReply del(const RedisArg& key) { return command("DEL", key); }
  /// Checks if the key exists
  bool exists(const RedisArg& key) { return command("EXISTS", key).toInt() > 0; }
  /// Deletes the key after the indicated time: false if there is no such key
  bool expire(const RedisArg& key, uint32_t seconds) { return command("EXPIRE", key, seconds).toInt() > 0; }
  /// Removes the expiration: false if there was none
  bool persist(const RedisArg& key) { return command("PERSIST", key).toInt() > 0; }
  /// Remaining time in seconds: -1 = does not expire, -2 = no such key
  RedisReply ttl(const RedisArg& key) { return command("TTL", key); }
  /// Type of the value: e.g. string, list, hash, set, zset or none
  RedisReply type(const RedisArg& key) { return command("TYPE", key); }
  /// Array of all keys which match the pattern: e.g. sensor:*
  RedisReply keys(const RedisArg& pattern) { return command("KEYS", pattern); }

  // ------------------------------------------------------------ Strings
  /// Sets a value: an existing expiration is removed
  bool set(const RedisArg& key, const RedisArg& value) { return isOk(command("SET", key, value)); }
  /// Sets a value which expires
  bool set(const RedisArg& key, const RedisArg& value, uint32_t seconds) { return isOk(command("SET", key, value, "EX", seconds)); }
  /// Provides the value: nil if there is no such key
  RedisReply get(const RedisArg& key) { return command("GET", key); }
  /// Adds text at the end of the value: the reply is the new length
  RedisReply append(const RedisArg& key, const RedisArg& value) { return command("APPEND", key, value); }
  /// Adds 1 and provides the new value
  RedisReply incr(const RedisArg& key) { return command("INCR", key); }
  /// Adds a number and provides the new value
  RedisReply incrBy(const RedisArg& key, int64_t delta) { return command("INCRBY", key, (long long)delta); }
  /// Subtracts 1 and provides the new value
  RedisReply decr(const RedisArg& key) { return command("DECR", key); }

  // ------------------------------------------------------------- Hashes
  /// Sets a field of a hash: the reply is 1 if the field is new
  RedisReply hset(const RedisArg& key, const RedisArg& field, const RedisArg& value) { return command("HSET", key, field, value); }
  /// Provides the value of a field: nil if it does not exist
  RedisReply hget(const RedisArg& key, const RedisArg& field) { return command("HGET", key, field); }
  /// Provides an array of fields and values: field1, value1, field2, value2...
  RedisReply hgetAll(const RedisArg& key) { return command("HGETALL", key); }
  /// Deletes a field: the reply is the number of deleted fields
  RedisReply hdel(const RedisArg& key, const RedisArg& field) { return command("HDEL", key, field); }
  /// Checks if the field exists
  bool hexists(const RedisArg& key, const RedisArg& field) { return command("HEXISTS", key, field).toInt() > 0; }
  /// Number of fields
  RedisReply hlen(const RedisArg& key) { return command("HLEN", key); }
  /// Adds a number to a field and provides the new value
  RedisReply hincrBy(const RedisArg& key, const RedisArg& field, int64_t delta) { return command("HINCRBY", key, field, (long long)delta); }

  // -------------------------------------------------------------- Lists
  /// Adds an entry at the beginning of a list: the reply is the new length
  RedisReply lpush(const RedisArg& key, const RedisArg& value) { return command("LPUSH", key, value); }
  /// Adds an entry at the end of a list: the reply is the new length
  RedisReply rpush(const RedisArg& key, const RedisArg& value) { return command("RPUSH", key, value); }
  /// Removes and provides the first entry: nil if the list is empty
  RedisReply lpop(const RedisArg& key) { return command("LPOP", key); }
  /// Removes and provides the last entry: nil if the list is empty
  RedisReply rpop(const RedisArg& key) { return command("RPOP", key); }
  /// Number of entries
  RedisReply llen(const RedisArg& key) { return command("LLEN", key); }
  /// Array of the entries from start to stop (inclusive): -1 is the last entry
  RedisReply lrange(const RedisArg& key, long start, long stop) { return command("LRANGE", key, start, stop); }
  /// Keeps only the entries from start to stop (inclusive)
  bool ltrim(const RedisArg& key, long start, long stop) { return isOk(command("LTRIM", key, start, stop)); }

  // --------------------------------------------------------------- Sets
  /// Adds a member to a set: the reply is 1 if it is new
  RedisReply sadd(const RedisArg& key, const RedisArg& member) { return command("SADD", key, member); }
  /// Removes a member: the reply is the number of removed members
  RedisReply srem(const RedisArg& key, const RedisArg& member) { return command("SREM", key, member); }
  /// Checks if the set contains the member
  bool sismember(const RedisArg& key, const RedisArg& member) { return command("SISMEMBER", key, member).toInt() > 0; }
  /// Array of all members
  RedisReply smembers(const RedisArg& key) { return command("SMEMBERS", key); }
  /// Number of members
  RedisReply scard(const RedisArg& key) { return command("SCARD", key); }

  // -------------------------------------------------------- Sorted Sets
  /// Adds a member to a sorted set or updates its score: the reply is 1 if it is new
  RedisReply zadd(const RedisArg& key, double score, const RedisArg& member) { return command("ZADD", key, score, member); }
  /// Removes a member: the reply is the number of removed members
  RedisReply zrem(const RedisArg& key, const RedisArg& member) { return command("ZREM", key, member); }
  /// Score of the member: nil if it does not exist
  RedisReply zscore(const RedisArg& key, const RedisArg& member) { return command("ZSCORE", key, member); }
  /// Number of members
  RedisReply zcard(const RedisArg& key) { return command("ZCARD", key); }
  /// Array of the members from start to stop (inclusive), sorted by score
  RedisReply zrange(const RedisArg& key, long start, long stop) { return command("ZRANGE", key, start, stop); }

  // ------------------------------------------------ Publish / Subscribe

  /// Defines the function which is called for the received messages
  void onMessage(MessageCallback cb) { callback = cb; }

  /// Sends a message: the reply contains the number of receivers
  RedisReply publish(const RedisArg& channel, const RedisArg& msg) { return command("PUBLISH", channel, msg); }

  /// Subscribes to a channel. After this the connection can only be used to
  /// receive messages until you have unsubscribed: use a separate RedisClient
  /// for other commands. You need to subscribe again after a disconnect
  bool subscribe(const RedisArg& channel) { return updateSubscription("SUBSCRIBE", channel); }
  /// Subscribes to all channels which match the pattern: e.g. sensor:*
  bool psubscribe(const RedisArg& pattern) { return updateSubscription("PSUBSCRIBE", pattern); }
  /// Ends the subscription of a channel
  bool unsubscribe(const RedisArg& channel) { return updateSubscription("UNSUBSCRIBE", channel); }
  /// Ends the subscription of a pattern
  bool punsubscribe(const RedisArg& pattern) { return updateSubscription("PUNSUBSCRIBE", pattern); }

  /// Number of active subscriptions
  int subscriptions() const { return subscriptionCount; }

  /// Processes the received messages: call it repeatedly in your loop() if you
  /// have subscribed to a channel.
  /// @return false if there is no connection
  bool doLoop() {
    if (!isOpen) return false;
    while (subscriptionCount > 0 && pending == 0 && isDataAvailable()) {
      RedisReply reply;
      budget = REDIS_MAX_REPLY;
      if (!read(reply, 0)) return false;
      isMessage(reply);
    }
    if (inputPos == inputLen && !client.connected()) {
      fail("ERR connection closed");
      return false;
    }
    return true;
  }

 protected:
  friend class RedisKey;
  friend class RedisTransaction;
  template <typename T>
  friend class RedisTopic;
  Client& client;
  RespWriter writer;
  std::string host, user, password, errorText;
  IPAddress ip;
  uint16_t port = 0;
  uint32_t timeout = REDIS_TIMEOUT;
  bool isOpen = false;
  size_t pending = 0;  // number of commands w/o reply
  bool isFlushed = true;
  int subscriptionCount = 0;
  MessageCallback callback;
  std::map<std::string, MessageCallback> listeners;  // of RedisTopic
  uint32_t lastSubscribe = 0;
  bool isTransaction = false;  // a new connection would lose its state
  size_t budget = 0;  // max number of bytes for the current reply
  uint8_t input[REDIS_IO_BUFFER];
  size_t inputPos = 0;
  size_t inputLen = 0;

  static bool isStatus(const RedisReply& reply, const char* text) {
    return reply.type() == RedisReply::Type::Status && reply.str() == text;
  }
  static bool isOk(const RedisReply& reply) {
    return isStatus(reply, "OK") || isStatus(reply, "QUEUED");
  }

  RedisReply failure(const char* text) {
    errorText = text;
    return RedisReply(RedisReply::Type::Error, errorText);
  }

  /// We don't know the state of the connection any more, so we close it
  bool fail(const char* text) {
    disconnect();
    errorText = text;
    return false;
  }

  void disconnect() {
    if (isOpen) client.stop();
    isOpen = false;
    pending = 0;
    subscriptionCount = 0;
    inputPos = inputLen = 0;
    isFlushed = true;
    writer.reset();
  }

  bool connect() {
    disconnect();
    int rc = host.empty() ? client.connect(ip, port)
                          : client.connect(host.c_str(), port);
    // some implementations return negative values for errors
    if (rc <= 0) return fail("ERR could not connect");
    isOpen = true;
#if REDIS_DESKTOP
    // the emulator waits for data in available() and read()
    client.setTimeout(0);
#endif
    if (password.empty()) return true;
    RedisReply reply = user.empty() ? command("AUTH", password)
                                    : command("AUTH", user, password);
    if (isOk(reply)) return true;
    std::string error = reply.str();
    return fail(error.c_str());
  }

  bool sendArgs(const RedisArg* args, size_t count) {
    if (port == 0) return fail("ERR not connected: call begin()");
    if (!isOpen || (pending == 0 && !client.connected())) {
      // the replies of the prior commands of the pipeline are lost
      if (pending > 0 || isTransaction) return fail("ERR connection closed");
      if (!connect()) return false;
    }
    writer.array(count);
    for (size_t j = 0; j < count; j++) {
      writer.bulk(args[j].data(), args[j].size());
    }
    if (writer.hasFailed()) return fail("ERR write failed");
    isFlushed = false;
    pending++;
    return true;
  }

  bool flushOutput() {
    if (isFlushed) return true;
    isFlushed = true;
    if (writer.flush()) return true;
    return fail("ERR write failed");
  }

  bool isDataAvailable() {
    return inputPos < inputLen || client.available() > 0;
  }

  /// Provides the next character or -1 if the connection was closed because of
  /// an error
  int readChar() {
    if (inputPos < inputLen) return input[inputPos++];
    uint32_t start = millis();
    while (true) {
      if (client.available() > 0) {
        int n = client.read(input, sizeof(input));
        if (n > 0) {
          inputLen = (size_t)n;
          inputPos = 1;
          return input[0];
        }
      } else if (!client.connected()) {
        fail("ERR connection closed");
        return -1;
      }
      if ((uint32_t)millis() - start >= timeout) {
        fail("ERR timeout");
        return -1;
      }
      delay(1);
    }
  }

  bool useBudget(size_t len) {
    if (len > budget) return fail("ERR reply is too big");
    budget -= len;
    return true;
  }

  bool readLine(std::string& line) {
    line.clear();
    while (true) {
      int c = readChar();
      if (c < 0) return false;
      if (c == '\n') break;
      if (!useBudget(1)) return false;
      line.push_back((char)c);
    }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return true;
  }

  bool read(RedisReply& reply, int depth) {
    reply = RedisReply();
    std::string line;
    if (!readLine(line)) return false;
    char kind = line.empty() ? 0 : line[0];
    if (!line.empty()) line.erase(0, 1);
    if (kind == '+' || kind == '-' || kind == ':') {
      reply.type_ = kind == '+'   ? RedisReply::Type::Status
                    : kind == '-' ? RedisReply::Type::Error
                                  : RedisReply::Type::Integer;
      reply.text.swap(line);
      return true;
    }
    int64_t len;
    if ((kind != '$' && kind != '*') || depth > 7 ||
        !RedisUtil::parseInt(line.data(), line.size(), len) || len < -1) {
      return fail("ERR invalid reply");
    }
    if (len == -1) return true;  // nil
    if (kind == '$') {
      if (len > (int64_t)budget) return fail("ERR reply is too big");
      budget -= (size_t)len;
      reply.type_ = RedisReply::Type::Bulk;
      return readBulk(reply.text, (size_t)len);
    }
    reply.type_ = RedisReply::Type::Array;
    if (len > (int64_t)(budget / sizeof(RedisReply))) {
      return fail("ERR reply is too big");
    }
    budget -= (size_t)len * sizeof(RedisReply);
    reply.elements.resize((size_t)len);
    for (auto& element : reply.elements) {
      if (!read(element, depth + 1)) return false;
    }
    return true;
  }

  bool readBulk(std::string& text, size_t len) {
    text.reserve(len);
    while (text.size() < len) {
      int c = readChar();
      if (c < 0) return false;
      text.push_back((char)c);
      size_t n = inputLen - inputPos;
      if (n > len - text.size()) n = len - text.size();
      text.append((const char*)input + inputPos, n);
      inputPos += n;
    }
    if (readChar() != '\r' || readChar() != '\n') {
      return isOpen ? fail("ERR invalid reply") : false;
    }
    return true;
  }

  /// Forwards published messages to the callback
  bool isMessage(const RedisReply& reply) {
    if (subscriptionCount == 0 || !reply.isArray()) return false;
    size_t size = reply.size();
    bool isPattern = size == 4 && reply[0].str() == "pmessage";
    if (!isPattern && !(size == 3 && reply[0].str() == "message")) return false;
    auto it = isPattern ? listeners.end() : listeners.find(reply[1].str());
    // a copy, because the function might change the subscriptions
    MessageCallback receiver = it != listeners.end() ? it->second : callback;
    if (receiver) receiver(reply[size - 2].str(), reply[size - 1].str());
    return true;
  }

  /// Processes the messages of the topics: subscribes again (max once per
  /// second) if the connection was lost
  bool processListeners() {
    if (doLoop() && subscriptionCount > 0) return true;
    if (listeners.empty()) return isOpen;
    if (lastSubscribe != 0 && (uint32_t)millis() - lastSubscribe < 1000) return false;
    lastSubscribe = millis() | 1;
    std::vector<std::string> channels;
    for (auto& entry : listeners) channels.push_back(entry.first);
    for (auto& channel : channels) {
      if (!subscribe(channel)) return false;
    }
    return true;
  }

  bool updateSubscription(const char* cmd, const RedisArg& name) {
    RedisReply reply = command(cmd, name);
    if (!reply.isArray()) return false;
    subscriptionCount = (int)reply[2].toInt();
    return true;
  }
};

}  // namespace tinyredis
