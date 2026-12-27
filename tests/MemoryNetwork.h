#pragma once
// In-memory implementation of the Arduino networking API: this proves that the
// library only uses the API which is passed to it and allows to test without
// any threads and delays.
#include <deque>
#include <map>
#include <memory>

#include "Arduino.h"
#include "Client.h"

struct MemoryPipe {
  std::deque<uint8_t> data;
  bool closed = false;
  bool blocked = false;    // does not accept any data
  size_t maxWrite = 1000;  // partial writes
};

class MemoryClient;

class MemoryServer {
 public:
  explicit MemoryServer(uint16_t port) : port(port) {}
  ~MemoryServer() { servers().erase(port); }
  void begin() { servers()[port] = this; }
  MemoryClient accept();

  static std::map<uint16_t, MemoryServer*>& servers() {
    static std::map<uint16_t, MemoryServer*> result;
    return result;
  }

  std::deque<MemoryClient> waiting;
  uint16_t port;
};

class MemoryClient : public Client {
 public:
  MemoryClient() = default;
  int connect(IPAddress, uint16_t port) override { return open(port); }
  int connect(const char*, uint16_t port) override { return open(port); }

  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    if (!out || out->closed || out->blocked) return 0;
    if (len > out->maxWrite) len = out->maxWrite;
    out->data.insert(out->data.end(), data, data + len);
    return len;
  }
  size_t write(const std::string& text) {
    return write((const uint8_t*)text.data(), text.size());
  }
  int available() override {
    if (in && in->data.empty() && onIdle) onIdle();
    return in ? (int)in->data.size() : 0;
  }
  int read() override {
    uint8_t c;
    return read(&c, 1) == 1 ? c : -1;
  }
  int read(uint8_t* data, size_t len) override {
    if (!in || in->data.empty()) return -1;
    size_t n = 0;
    for (; n < len && !in->data.empty(); n++) {
      data[n] = in->data.front();
      in->data.pop_front();
    }
    return (int)n;
  }
  int peek() override { return in && !in->data.empty() ? in->data[0] : -1; }
  void flush() override {}
  void stop() override {
    if (in) in->closed = true;
    if (out) out->closed = true;
    in.reset();
    out.reset();
  }
  uint8_t connected() override {
    return in && (!in->closed || !in->data.empty());
  }
  operator bool() override { return in != nullptr; }

  std::shared_ptr<MemoryPipe> in, out;
  /// is called when we wait for data: e.g. to run the server
  std::function<void()> onIdle;

 protected:
  int open(uint16_t port) {
    auto it = MemoryServer::servers().find(port);
    if (it == MemoryServer::servers().end()) return 0;
    in = std::make_shared<MemoryPipe>();
    out = std::make_shared<MemoryPipe>();
    MemoryClient peer;
    peer.in = out;
    peer.out = in;
    it->second->waiting.push_back(peer);
    return 1;
  }
};

inline MemoryClient MemoryServer::accept() {
  if (waiting.empty()) return MemoryClient();
  MemoryClient result = waiting.front();
  waiting.pop_front();
  return result;
}
