# Redis Server

A server consists of 3 objects: the network server of your platform, the `RedisDatabase` with the data and the
`RedisServer` which connects them.

```C++
#include <WiFi.h>
#include "RedisServer.h"

WiFiServer wifi(6379);
RedisDatabase db;
RedisServer<WiFiServer> server(wifi, db);

void setup() {
  WiFi.begin("ssid", "password");
  while (WiFi.status() != WL_CONNECTED) delay(500);
  server.begin();
}

void loop() { server.doLoop(); }
```

```
> redis-cli -h 192.168.1.50 set hello world
OK
```

`doLoop()` does not wait for any data, so you can do other things in your `loop()`. It only has to wait if a client does
not accept its replies: such a client is disconnected after 2 seconds.

By default up to 4 clients can be connected at the same time: see [Configuration](configuration.md).

The network server just needs the methods `begin()` and `accept()`, where `accept()` returns an Arduino `Client`.

## Settings

| Method | |
|---|---|
| `db.setPassword("secret")` | The clients must log in with AUTH |
| `db.setMaxMemory(50000)` | Memory limit in bytes. If it is exceeded, commands that need memory fail with an OOM error. With a [storage](storage.md) the values which were not used recently are removed from the RAM first. 0 = unlimited |
| `db.setTime(seconds)` | Unix time: only needed for EXPIREAT, EXAT, TIME etc. on boards other than ESP32 and ESP8266 |
| `server.setIdleTimeout(ms)` | Closes connections which are not used: the default is 5 minutes. Subscribers are never closed. 0 = never |

The protocol is not encrypted, so passwords and data can be read by others in the same network: do not make the server
available in the internet.

## Data

The data is only kept in RAM. Use a [storage](storage.md) if it must be available after a restart.

## Using the Database in your own Sketch

Pass a `RedisLocalConnection` to the client in order to access the database of your own server without any network:

```C++
#include "TinyREDIS.h"

RedisLocalConnection local(db);
RedisClient redis(local);
...
redis.begin("local");
redis.hset("sensor", "temperature", 21.5);
redis.publish("sensor", 21.5);     // informs all remote subscribers
```

All functions of the [client](client.md) can be used. See the [server-local](../examples/server-local/server-local.ino)
example for a complete sketch.

The database is not thread safe: use the server and the local connection from the same task.
