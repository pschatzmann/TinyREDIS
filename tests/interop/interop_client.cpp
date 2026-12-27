// Tests the RedisClient with an official server: the port is defined with
// REDIS_TEST_PORT. The content of the database is deleted!
#include <WiFi.h>
#include <WiFiClient.h>

#include "../TestHarness.h"

static uint16_t port = 0;

TEST_CASE(commands) {
  WiFiClient net;
  RedisClient redis(net);
  CHECK(redis.begin("127.0.0.1", port));
  CHECK(redis.flushDb());
  CHECK(redis.ping());
  CHECK(redis.set("a", 21.5));
  CHECK(redis.get("a").toDouble() == 21.5);
  CHECK(redis.get("nix").isNil());
  CHECK(redis.set("t", "x", 100));
  CHECK(redis.ttl("t").toInt() == 100);
  CHECK(redis.incr("n").toInt() == 1);
  CHECK(redis.incr("t").isError());
  CHECK_STR(redis.lastError(), "ERR value is not an integer or out of range");
  redis.hset("h", "f1", 1);
  redis.hset("h", "f2", 2);
  CHECK(redis.hgetAll("h").size() == 4);
  for (int j = 0; j < 500; j++) redis.send("RPUSH", "l", j);
  for (int j = 0; j < 500; j++) CHECK(redis.receive().toInt() == j + 1);
  RedisReply list = redis.lrange("l", 0, -1);
  CHECK(list.size() == 500 && list[499].toInt() == 499);
  redis.zadd("z", 1.5, "b");
  redis.zadd("z", 1, "a");
  CHECK_STR(redis.zrange("z", 0, 0)[0].str(), "a");
  CHECK(redis.zscore("z", "b").toDouble() == 1.5);
  std::string big(500000, 'x');
  CHECK(redis.set("big", big));
  CHECK(redis.get("big").str() == big);
  redis.command("MULTI");
  redis.command("MGET", "a", "nix");
  RedisReply exec = redis.command("EXEC");
  CHECK(exec.size() == 1 && exec[0].size() == 2 && exec[0][1].isNil());
  CHECK(redis.info().str().find("redis_version") != std::string::npos);
  CHECK(redis.flushDb());
}

TEST_CASE(publish_subscribe) {
  WiFiClient net, net2;
  RedisClient redis(net), sub(net2);
  std::string log;
  sub.onMessage([&](const std::string& channel, const std::string& msg) {
    log += channel + "=" + msg + ";";
  });
  CHECK(redis.begin("127.0.0.1", port));
  CHECK(sub.begin("127.0.0.1", port));
  CHECK(sub.subscribe("ch"));
  CHECK(sub.psubscribe("p*"));
  CHECK(redis.publish("ch", 1).toInt() == 1);
  CHECK(redis.publish("p1", 2).toInt() == 1);
  uint32_t start = millis();
  while (log.size() < 10 && millis() - start < 2000) sub.doLoop();
  CHECK_STR(log, "ch=1;p1=2;");
  CHECK(sub.unsubscribe("ch"));
  CHECK(sub.punsubscribe("p*"));
  CHECK(sub.ping());
}

TEST_CASE(password) {
  WiFiClient net;
  RedisClient redis(net);
  CHECK(redis.begin("127.0.0.1", port));
  CHECK(!redis.command("CONFIG", "SET", "requirepass", "secret").isError());
  redis.setPassword("secret");
  redis.command("QUIT");
  CHECK(redis.ping());  // automatic reconnect with login
  redis.setPassword("wrong");
  CHECK(!redis.begin("127.0.0.1", port));
  redis.setPassword("secret", "default");
  CHECK(redis.begin("127.0.0.1", port));
  CHECK(!redis.command("CONFIG", "SET", "requirepass", "").isError());
}

int main() {
  const char* text = getenv("REDIS_TEST_PORT");
  if (text == nullptr) {
    printf("REDIS_TEST_PORT is not defined (the database will be deleted!)\n");
    return 1;
  }
  port = (uint16_t)atoi(text);
  return runTests();
}
