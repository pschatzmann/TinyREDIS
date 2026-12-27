# Configuration

Define these values before including the library:

```C++
#define REDIS_MAX_CLIENTS 8
#include "RedisServer.h"
```

If you include the library in more than one file, the values must be the same everywhere.

| Define | Microcontroller | Desktop | |
|---|---|---|---|
| `REDIS_MAX_CLIENTS` | 4 | 32 | Connections at the same time |
| `REDIS_MAX_MEMORY` | 96k ESP32 and RP2040, 16k ESP8266, 8k others | unlimited | Default for `setMaxMemory()` |
| `REDIS_MAX_BULK` | 8k | 16M | Max size of a key or value |
| `REDIS_MAX_REQUEST` | 16k | 32M | Max size of a command with all arguments |
| `REDIS_MAX_ARGS` | 256 | 65536 | Max number of arguments of a command |
| `REDIS_MAX_REPLY` | 32k | 256M | Max size of a reply that is accepted by the client |
| `REDIS_IO_BUFFER` | 256 | 4096 | Read and write buffers |
| `REDIS_TIMEOUT` | 5000 | 5000 | Time in ms the client waits for a reply |
| `REDIS_WRITE_TIMEOUT` | 2000 | 2000 | Time in ms after which a peer that does not accept any data is disconnected |
| `REDIS_IDLE_TIMEOUT` | 300000 | 0 | Default for `setIdleTimeout()` |
| `REDIS_USE_NAMESPACE` | true | true | Set it to false if you do not want to import the `tinyredis` namespace automatically |
| `REDIS_MALLOC`, `REDIS_FREE` | malloc, free | | e.g. `ps_malloc` to store the data in PSRAM |

## Memory

Each connected client needs about 600 bytes in addition to the data and the memory of the network library. Use the command `INFO memory` to see how much memory is used.

The memory limit is checked before a command is executed, so leave enough free heap for the largest command and its
result: a microcontroller restarts when it runs out of memory.
