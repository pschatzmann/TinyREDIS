# Redis Client

Pass any Arduino `Client` to the constructor: e.g. a `WiFiClient`, `EthernetClient` or `WiFiClientSecure`.

```C++
#include <WiFi.h>
#include "RedisClient.h"

WiFiClient wifi;
RedisClient redis(wifi);
...
if (!redis.begin("192.168.1.44")) Serial.println(redis.lastError());

redis.set("temperature", 21.5);
redis.set("status", "ok", 60);                      // expires after 60 seconds
float value = redis.get("temperature").toDouble();

// any command can be executed
RedisReply reply = redis.command("HSET", "sensor", "temp", 21.5, "humidity", 60);
if (reply.isError()) Serial.println(reply.c_str());

for (auto& item : redis.command("LRANGE", "history", 0, -1)) Serial.println(item.c_str());
```

The client connects again if the connection was lost. A command is never repeated: if the connection breaks during its
execution you get an error.

There are functions for the most important commands: they have the same name as the command (e.g. `hset()`, `lpush()`,
`zadd()`). Everything else can be executed with `command()`. Keys and values can be a `const char*`, `String`,
`std::string` or number. Use `RedisArg(data, size)` for binary data.

## Settings

| Method | |
|---|---|
| `redis.setPassword("secret")` | Password for the login: call it before `begin()`. The user name can be passed as second argument |
| `redis.setTimeout(ms)` | Max waiting time for a reply: the default is 5 seconds |

## Replies

Functions like `set()` or `expire()` return a `bool`. The others provide a `RedisReply`:

| Method | |
|---|---|
| `isError()` | The command has failed: `c_str()` provides the error message |
| `isNil()` | The value does not exist |
| `c_str()`, `str()` | Value as text |
| `toInt()`, `toDouble()` | Value as number. The result for missing or invalid values can be defined as argument: the default is 0 |
| `size()`, `reply[index]` | Access to arrays (e.g. of LRANGE). You can also use a `for` loop |

`redis.lastError()` provides the last error message.

## Publish / Subscribe

A connection with subscriptions can only receive messages, so use a separate client to send commands.

```C++
redis.onMessage([](const std::string& channel, const std::string& message) { ... });
redis.subscribe("led");      // then call redis.doLoop() in your loop()
```

Use `psubscribe("sensor*")` to receive the messages of all channels that match a pattern. The subscriptions are lost with
the connection: `doLoop()` returns false and you need to call `begin()` and `subscribe()` again, as shown in the
[client-subscribe](../examples/client-subscribe/client-subscribe.ino) example.

## Pipelining

You can send multiple commands without waiting for each reply, which is much faster. Call `receive()` once for each of them:

```C++
for (int j = 0; j < 10; j++) redis.send("RPUSH", "list", j);
for (int j = 0; j < 10; j++) redis.receive();
```
