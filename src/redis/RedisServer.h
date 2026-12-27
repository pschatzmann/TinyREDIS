#pragma once
#include "RedisConnection.h"

namespace tinyredis {

/**
 * @brief Makes a RedisDatabase available in the network, so that it can be
 * accessed by any Redis client (e.g. redis-cli).
 *
 * The network is defined by the server object that you pass in the constructor:
 * any class which follows the Arduino networking API can be used (e.g.
 * WiFiServer, EthernetServer). The only requirements are the methods begin()
 * and accept(), which must return a Client object.
 *
 * @tparam TServer type of the network server, e.g. WiFiServer
 * @ingroup redis_server
 */
template <typename TServer>
class RedisServer {
 public:
  /// Client type of the network server
  using ClientType = decltype(std::declval<TServer&>().accept());

  RedisServer(TServer& server, RedisDatabase& database)
      : server(server), db(database) {}
  ~RedisServer() { end(); }
  RedisServer(const RedisServer&) = delete;
  RedisServer& operator=(const RedisServer&) = delete;

  /// Starts the network server
  void begin() { server.begin(); }

  /// Closes all connections. The network server is not stopped
  void end() {
    for (auto& slot : slots) disconnect(slot);
  }

  /// Accepts new clients and processes the available requests: call it
  /// repeatedly in your loop(). It does not wait for any data: only on the
  /// ESP32 the other tasks get 1 ms if there was nothing to do.
  void doLoop() {
    acceptClient(server, 0);
    bool isIdle = true;
    for (auto& slot : slots) {
      if (process(slot)) isIdle = false;
    }
    db.doLoop();
    if (isIdle && REDIS_IDLE_DELAY > 0) delay(REDIS_IDLE_DELAY);
  }

  /// Number of connected clients
  int connectionCount() const {
    int count = 0;
    for (auto& slot : slots) {
      if (slot.connection != nullptr) count++;
    }
    return count;
  }

  /// Closes connections which are idle for the indicated time: 0 = never
  void setIdleTimeout(uint32_t ms) { idleTimeout = ms; }

  RedisDatabase& database() { return db; }

 protected:
  /// The buffers are only allocated while a client is connected
  struct Slot {
    ClientType client;
    RedisConnection* connection = nullptr;
    uint32_t lastActivity = 0;
  };

  TServer& server;
  RedisDatabase& db;
  Slot slots[REDIS_MAX_CLIENTS];
  uint32_t idleTimeout = REDIS_IDLE_TIMEOUT;

  // hasClient() is optional: it avoids that we wait in accept()
  template <typename S>
  auto acceptClient(S& s, int) -> decltype(s.hasClient(), void()) {
    if (s.hasClient()) acceptClient(s, 0L);
  }

  template <typename S>
  void acceptClient(S& s, long) {
    ClientType client = s.accept();
    if (!client) return;
    for (auto& slot : slots) {
      if (slot.connection != nullptr) continue;
      slot.client = client;
      setup(slot.client, 0);
      slot.connection = new RedisConnection(db, slot.client);
      slot.connection->begin();
      slot.lastActivity = millis();
      return;
    }
    const char* error = "-ERR max number of clients reached\r\n";
    client.write((const uint8_t*)error, strlen(error));
    client.stop();
  }

  // setNoDelay() is optional: replies should be sent immediately
  template <typename C>
  static auto setup(C& client, int)
      -> decltype(client.setNoDelay(true), void()) {
    client.setNoDelay(true);
    setup(client, 0L);
  }

  template <typename C>
  static void setup(C& client, long) {
#if REDIS_DESKTOP
    // the emulator waits for data in available() and read()
    client.setTimeout(0);
#else
    (void)client;
#endif
  }

  /// @return true if some data was received
  bool process(Slot& slot) {
    if (slot.connection == nullptr) return false;
    uint32_t now = millis();
    if (slot.client.available() > 0) {
      uint8_t buffer[REDIS_IO_BUFFER];
      int len = slot.client.read(buffer, sizeof(buffer));
      if (len <= 0) return false;
      slot.lastActivity = now;
      if (!slot.connection->receive(buffer, (size_t)len)) disconnect(slot);
      return true;
    }
    if (!slot.client.connected() || slot.connection->hasFailed()) {
      disconnect(slot);
    } else if (idleTimeout > 0 && now - slot.lastActivity >= idleTimeout &&
               !slot.connection->isSubscriber()) {
      disconnect(slot);
    }
    return false;
  }

  void disconnect(Slot& slot) {
    if (slot.connection == nullptr) return;
    delete slot.connection;
    slot.connection = nullptr;
    slot.client.stop();
  }
};

}  // namespace tinyredis
