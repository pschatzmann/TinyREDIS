// End to end tests with real TCP connections: WiFiClient <-> WiFiServer. The
// server is running in a separate thread.
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiServer.h>

#include <atomic>
#include <thread>

#include "TestHarness.h"

#ifndef TEST_PORT
#define TEST_PORT 16379
#endif

TEST_CASE(tcp_commands) {
  WiFiClient net;
  RedisClient redis(net);
  CHECK(redis.begin("127.0.0.1", TEST_PORT));
  CHECK(redis.set("a", "hello"));
  CHECK_STR(redis.get("a").str(), "hello");
  uint32_t start = millis();
  for (int j = 0; j < 500; j++) redis.incr("n");
  CHECK(redis.get("n").toInt() == 500);
  // no waiting in the network api
  CHECK(millis() - start < 5000);
  std::string big(bigSize(1000000), 'x');
  CHECK(redis.set("big", big));
  CHECK(redis.get("big").str() == big);
}

TEST_CASE(tcp_parallel_clients) {
  // on a microcontroller we can have only a few connections
  const int count = REDIS_MAX_CLIENTS > 8 ? 8 : REDIS_MAX_CLIENTS - 2;
  std::vector<std::thread> threads;
  std::atomic<int> errors{0};
  for (int t = 0; t < count; t++) {
    threads.emplace_back([&errors]() {
      WiFiClient net;
      RedisClient redis(net);
      if (!redis.begin("127.0.0.1", TEST_PORT)) errors++;
      for (int j = 0; j < 100; j++) {
        if (redis.incr("parallel").isError()) errors++;
      }
    });
  }
  for (auto& t : threads) t.join();
  WiFiClient net;
  RedisClient redis(net);
  redis.begin("127.0.0.1", TEST_PORT);
  CHECK(errors == 0);
  CHECK(redis.get("parallel").toInt() == count * 100);
}

TEST_CASE(tcp_subscribe) {
  WiFiClient net1, net2;
  RedisClient sub(net1), redis(net2);
  CHECK(sub.begin("127.0.0.1", TEST_PORT));
  CHECK(redis.begin("127.0.0.1", TEST_PORT));
  int count = 0;
  sub.onMessage([&](const std::string&, const std::string& msg) {
    CHECK(msg == std::to_string(count));
    count++;
  });
  CHECK(sub.subscribe("ch"));
  for (int j = 0; j < 50; j++) {
    CHECK(redis.publish("ch", j).toInt() == 1);
    // microcontrollers can buffer only a few messages: a subscriber which does
    // not read them is disconnected
    if (j % 4 == 3) sub.doLoop();
  }
  uint32_t start = millis();
  while (count < 50 && millis() - start < 2000) sub.doLoop();
  CHECK(count == 50);
}

TEST_CASE(tcp_disconnect) {
  WiFiClient net1, net2;
  RedisClient first(net1), second(net2);
  first.begin("127.0.0.1", TEST_PORT);
  second.begin("127.0.0.1", TEST_PORT);
  first.command("CLIENT", "SETNAME", "first");
  first.end();
  uint32_t start = millis();
  bool found = true;
  while (found && millis() - start < 2000) {
    found = second.command("CLIENT", "LIST").str().find("name=first") != std::string::npos;
  }
  CHECK(!found);
  // no server on this port
  CHECK(!first.begin("127.0.0.1", 1));
}

int main() {
  std::atomic<bool> active{true}, started{false};
  std::thread serverThread([&]() {
    WiFiServer network(TEST_PORT);
    RedisDatabase db;
    RedisServer<WiFiServer> server(network, db);
    server.begin();
    started = true;
    while (active) server.doLoop();
  });
  while (!started) delay(1);
  int result = runTests();
  active = false;
  serverThread.join();
  return result;
}
