#pragma once
#include "RedisConnection.h"

namespace tinyredis {

/**
 * @brief Arduino Client which is directly connected to a RedisDatabase in the
 * same sketch. Pass it to the RedisClient to access the data of your own
 * server: no network is involved.
 *
 * Use it from the same task as the RedisServer.
 * @ingroup redis_server
 */
class RedisLocalConnection : public Client {
 public:
  explicit RedisLocalConnection(RedisDatabase& db) : connection(db, output) {}

  int connect(IPAddress, uint16_t) override { return connectLocal(); }
  int connect(const char*, uint16_t) override { return connectLocal(); }

  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    if (!connection.isActive()) return 0;
    if (!connection.receive(data, len)) connection.end();
    return len;
  }
  using Print::write;

  int available() override { return (int)(output.data.size() - output.pos); }
  int read() override {
    uint8_t c;
    return read(&c, 1) == 1 ? c : -1;
  }
  int read(uint8_t* data, size_t len) override {
    size_t n = (size_t)available();
    if (n == 0) return -1;
    if (n > len) n = len;
    memcpy(data, output.data.data() + output.pos, n);
    output.pos += n;
    if (output.pos == output.data.size()) output.clear();
    return (int)n;
  }
  int peek() override {
    return available() > 0 ? (uint8_t)output.data[output.pos] : -1;
  }
  void flush() override {}
  void stop() override {
    connection.end();
    output.clear();
  }
  uint8_t connected() override {
    return connection.isActive() || available() > 0;
  }
  operator bool() override { return connected(); }

 protected:
  /// Collects the replies
  struct Output : public Print {
    StoredString data;
    size_t pos = 0;

    size_t write(uint8_t c) override { return write(&c, 1); }
    size_t write(const uint8_t* buffer, size_t len) override {
      data.append((const char*)buffer, len);
      return len;
    }
    void clear() {
      StoredString().swap(data);
      pos = 0;
    }
  };

  Output output;
  RedisConnection connection;

  int connectLocal() {
    output.clear();
    connection.begin();
    return 1;
  }
};

}  // namespace tinyredis
