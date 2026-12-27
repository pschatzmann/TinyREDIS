# Storing the Data in Files

By default a `RedisDatabase` keeps all data in RAM. Pass a `RedisFileStorage` to store it on an SD card or in the flash
memory, so that it is still available after a restart:

```C++
#include <SD.h>
#include <WiFi.h>
#include "RedisServer.h"      // must be after SD.h

WiFiServer wifi(6379);
RedisFileStorage<SDClass> storage(SD, "/redis");
RedisDatabase db(storage);
RedisServer<WiFiServer> server(wifi, db);

void setup() {
  ...
  SD.begin(5);
  if (!db.begin()) Serial.println("Could not open the database");
  server.begin();
}
```

You can use any file system with the API of the Arduino SD library or the FS API of the ESP32 and ESP8266. On the ESP32
`SDClass` can be used for all of them, e.g. `RedisFileStorage<SDClass> storage(LittleFS)`. Include the header of the
file system before `RedisServer.h`.

## Variants

| | Setup | |
|---|---|---|
| Memory only | `RedisDatabase db;` | Fastest. The data is lost after a restart |
| Files with cache | `RedisDatabase db(storage);` | Values which have been used recently are kept in RAM, up to the limit defined by `setMaxMemory()` |
| Files only | `db.setCached(false);` | Needs the least RAM, but each command must read the file |

The keys are always kept in RAM, so commands like EXISTS, TTL, KEYS or SCAN do not access any files. If the keys alone
exceed the memory limit, you get an OOM error when you add data.

## Writing

Each change is written before the client gets the reply. You can collect the changes instead: this is much faster if the
same keys are updated frequently and reduces the wear of the memory card, but the last changes are lost when the power fails.

```C++
db.setWriteDelay(5000);   // write the changes after 5 seconds
db.save();                // write all changes now, e.g. before a restart
```

Clients can use the SAVE command to write all changes.

If the data can not be written (e.g. because the card is full) the clients get a MISCONF error. The change stays in RAM
and the library tries again to write it every second. Until this is successful all further changes are rejected.

## Good to know

- Each key is stored in a separate file and a change writes the complete value: adding an entry to a list with 1000
  entries writes all of them. Prefer many small values over a few big ones.
- Each value must fit into RAM together with the other values that are used by the same command.
- A new version is written before the old one is deleted, so a power failure does not damage the existing data. This is
  valid for each key: commands and transactions which change multiple keys might only be stored partially.
- Set up the clock (e.g. with NTP or `db.setTime()`) before you call `db.begin()`, if you use keys which expire.
  If the time is not known, they continue with the remaining time from when they were last saved.
- Files which can not be read are ignored, but not deleted: `storage.invalidFiles()` provides their number.
- Do not use the directory for any other files.
