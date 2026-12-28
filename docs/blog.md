# TinyREDIS: A Redis Server that Fits on Your Microcontroller

What if your ESP32 could be a database? One that you can query from your PC, from Python, or from the microcontroller in the next room, without inventing yet another protocol?

That is exactly what my new Arduino library [TinyREDIS](https://github.com/pschatzmann/TinyREDIS) does. Upload a tiny sketch, open a terminal on your PC and type:

```
> redis-cli -h 192.168.1.50 set hello world
OK
> redis-cli -h 192.168.1.50 get hello
"world"
```

No Raspberry Pi, no Docker, no cloud. The answer comes straight from the microcontroller!

## Why Redis?

Two problems show up in almost every microcontroller project:

- **There is never enough RAM.** You want to keep a history of your measurements, but the memory is already used up.
- **Data wants to be shared.** The sensor is in the garden, the display is in the kitchen and the nice charts are on your PC. So you end up designing a small protocol, writing a parser, and doing it all over again in the next project.

[Redis](https://redis.io) solves both. It is a wonderfully simple key/value database that you access over the network. Its protocol is so lightweight that a microcontroller can easily speak it, and there are client libraries for practically every programming language.

And it is much more than a place to store single values: you also get lists, hashes, sets, sorted sets, keys that expire automatically, transactions and publish/subscribe messages.

## Why Another Library?

A fair question! There are already Redis libraries for Arduino. The best known one is [arduino-redis](https://github.com/electric-sheep-co/arduino-redis): if all you need is a client for an ESP32 or ESP8266, have a look at it.

I wanted more than that:

- **A server, not just a client.** The existing libraries expect that a Redis server is already running somewhere. The official server needs an operating system and far more memory than a microcontroller has. With TinyREDIS the microcontroller itself is the server.
- **Any network.** You pass the Arduino network objects to the constructor: WiFi, Ethernet, or TLS for the client. The library does not care which one it is.
- **Data that survives a restart.** The server can store its data in files, e.g. on an SD card, and uses the RAM as a cache.
- **C++ instead of commands.** You can work with a remote list or map as if it were a normal C++ container. This is my favorite part, see below.
- **Development on the desktop.** The same code compiles with CMake on your PC, so you can develop and debug without uploading a sketch each time.

Client and server come in the same header-only library, so you can start with one and add the other whenever you need it.

## Your Own Server in a Few Lines

This is the complete sketch for an ESP32:

```C++
#include <WiFi.h>
#include "RedisServer.h"

WiFiServer wifi(6379);
RedisDatabase db;
RedisServer<WiFiServer> server(wifi, db);

void setup() {
  Serial.begin(115200);
  WiFi.begin("ssid", "password");
  WiFi.setSleep(false);  // faster replies
  while (WiFi.status() != WL_CONNECTED) delay(500);
  Serial.println(WiFi.localIP());
  server.begin();
}

void loop() { server.doLoop(); }
```

That's it. Python can use it right away with the standard `redis` package:

```Python
import redis

db = redis.Redis(host="192.168.1.50", protocol=2, decode_responses=True)
db.set("brightness", 80)
print(db.get("brightness"))
```

If your ESP32 or RP2350 has PSRAM, the data goes there automatically. An ESP32 with 4 MB of PSRAM was able to store 12,000 keys with values of 100 bytes!

## The Fun Part: Containers that Live on the Network

Redis commands are easy to learn, but why not use what we already know from C++? TinyREDIS provides collection classes which are inspired by the Standard Template Library:

```C++
#include <WiFi.h>
#include "RedisCollections.h"

WiFiClient wifi;
RedisClient redis(wifi);

RedisValue<long> starts(redis, "starts");
RedisMap<String, float> sensors(redis, "sensor:kitchen");
RedisRingBuffer<float> history(redis, "history:kitchen", 100, true);  // the last 100 values
```

After connecting to the WiFi and calling `redis.begin("192.168.1.50")`, you just use them:

```C++
++starts;
sensors["temperature"] = 21.5;
sensors["humidity"] = 40;
history.push_back(21.5);

for (auto& entry : sensors) {
  Serial.print(entry.first);
  Serial.print(": ");
  Serial.println(entry.second);
}
```

It looks like ordinary C++, but the data is on the server. Restart your device and the values are still there. Use the same name on a second device and both share the same map!

There are also vectors, deques, sets, sorted sets, queues, priority queues, bitsets and strings. A queue is a great way to send commands to a device: one side calls `push()`, the other one `pop()`, and each command is delivered only once.

## Don't Ask, Get Notified: Events

Storing data is only half of the story. Often you want to know *immediately* when something happens: a button was pressed, the door was opened, the light should go on. Asking the server again and again is slow and wasteful.

With publish/subscribe a device just subscribes to a topic and gets called when there is a new value:

```C++
WiFiClient wifiEvents;
RedisClient events(wifiEvents);  // a separate connection for the events
RedisTopic<int> brightness(events, "brightness");
const int LED_PIN = 2;

void setup() {
  // connect to the WiFi first
  events.begin("192.168.1.50");
  brightness.subscribe([](const int& value) { analogWrite(LED_PIN, value); });
}

void loop() { brightness.doLoop(); }
```

Now dim the LED from your PC:

```
> redis-cli -h 192.168.1.50 publish brightness 80
```

Several devices can listen to the same topic, and the sender does not need to know any of them. Other microcontrollers simply call `brightness.publish(80)`. If the connection is lost, the topic subscribes again automatically.

Does this remind you of MQTT? It is the same idea, but here your events and your data share one server, and that server can be a microcontroller. Just keep in mind that events are not stored: a device that is offline misses them. If a message should wait until it is picked up, use a queue instead.

## Is It Really Compatible?

I did not want something that is only *almost* Redis. So the automatic tests send thousands of random commands to both TinyREDIS and the official Redis server, and compare the replies, including the error messages. The same tests also run `redis-cli` and `redis-benchmark` against TinyREDIS.

It is a subset, of course: there are no streams, scripts or clusters. The [supported commands](https://github.com/pschatzmann/TinyREDIS/wiki/Client#supported-commands) are listed in the Wiki.

## Good to Know

- You need a board with the C++ standard library, e.g. an ESP32, ESP8266, Raspberry Pi Pico W or Arduino UNO R4 WiFi. The classic AVR boards (Uno, Mega) are not supported.
- The server does not encrypt the data. You can set a password, but keep it in your local network.
- By default a server on a microcontroller accepts up to 4 connections at the same time. You can increase this with a `#define`.
- Without a storage the server keeps everything in RAM, so the data is gone after a restart of the server.

## Give It a Try!

What could you build with it? A shared memory for all your sensors, a remote control with a command queue, a data logger with an SD card, a doorbell that notifies every room, or a display that shows what the rest of the house is doing.

- [TinyREDIS on GitHub](https://github.com/pschatzmann/TinyREDIS)
- [Tutorial](https://github.com/pschatzmann/TinyREDIS/wiki/Tutorial): no Redis knowledge needed
- [Documentation](https://github.com/pschatzmann/TinyREDIS/wiki)

It is open source with an MIT license. I am curious to see what you will do with it, so let me know. And if you like it, leave a star on GitHub!
