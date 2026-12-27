#pragma once
#include <algorithm>

#include "RedisStorage.h"

// SD API modes. FILE_READ and FILE_WRITE are platform specific, so the header
// of the file system (e.g. SD.h) must be included before this file.
#if defined(FILE_READ) && defined(FILE_WRITE)
#define REDIS_HAS_FILE_MODES 1
#else
#define REDIS_HAS_FILE_MODES 0
#endif

#if defined(ESP32) && defined(FS_H)
// on the ESP32 all file systems (SD, SD_MMC, LittleFS...) are a fs::FS
using SDClass = fs::FS;
#endif

namespace tinyredis {

/**
 * @brief Stores each value in a separate file.
 *
 * Works with all file systems which provide the API of the Arduino SD library
 * or the FS API of the ESP32 and ESP8266: e.g. SD, SD_MMC, LittleFS.
 *
 * A change is written to a new file before the old one is deleted, so that a
 * power failure does not damage any existing data. The file names are in 8.3
 * format: 8 digit hash of the key, 2 digit number, A or B. The number is used to
 * distinguish keys with the same hash; A and B are used alternately.
 *
 * @tparam TFileSystem class of the file system, e.g. SDClass or fs::FS
 * @ingroup redis_storage
 */
template <typename TFileSystem>
class RedisFileStorage : public RedisStorage {
 public:
  /// The directory is created if it does not exist
  explicit RedisFileStorage(TFileSystem& fs, const char* directory = "/redis")
      : fs(fs), directory(directory) {}

  bool begin(Callback callback) override {
    invalid = 0;
    sequence = 0;
    if (!fs.exists(directory.c_str()) && !fs.mkdir(directory.c_str())) {
      return false;
    }
    FileType dir = openFile(directory.c_str(), false);
    if (!dir) return false;
    std::vector<Entry> entries;
    while (true) {
      FileType file = dir.openNextFile();
      if (!file) break;
      Entry entry;
      RedisRecord record;
      if (!file.isDirectory() && parseName(file.name(), entry)) {
        if (readHeader(file, record) &&
            StoredKey::hashOf(record.key) == entry.hash) {
          record.id = entry.id;
          entry.sequence = record.sequence;
          if (record.sequence > sequence) sequence = record.sequence;
          entries.push_back(entry);
          callback(record);
        } else {
          // we don't delete it, because this could be a temporary read error
          invalid++;
        }
      }
      file.close();
    }
    dir.close();
    removeDuplicates(entries, callback);
    return true;
  }

  bool load(const StoredKey& key, StoredValue& value) override {
    RedisRecord record;
    StoredValue result;
    if (!readFile(key.hash, value.storageId, record, result) ||
        record.key != key.name || record.type != value.type()) {
      return false;
    }
    value.setContent(result);
    return true;
  }

  bool save(const StoredKey& key, StoredValue& value, uint64_t unixExpires,
            uint64_t remaining) override {
    uint16_t oldId = value.storageId;
    uint16_t newId = oldId == 0 ? newRecord(key.hash) : otherId(oldId);
    if (newId == 0) return false;
    // determine the size and checksum
    Counter counter;
    RedisSerializer::write(counter, value);
    uint8_t header[kHeaderSize] = {'T', 'R', 'D', 'B', kVersion};
    header[5] = (uint8_t)value.type();
    RedisSerializer::put(header + 8, ++sequence, 4);
    RedisSerializer::put(header + 12, counter.size, 4);
    RedisSerializer::put(header + 16, counter.crc, 4);
    RedisSerializer::put(header + 20, unixExpires, 8);
    RedisSerializer::put(header + 28, remaining, 8);
    RedisSerializer::put(header + 36, key.name.size(), 4);
    const uint8_t* name = (const uint8_t*)key.name.data();
    uint32_t crc = RedisSerializer::crc32(0, header, kHeaderSize);
    crc = RedisSerializer::crc32(crc, name, key.name.size());
    uint8_t crcData[4];
    RedisSerializer::put(crcData, crc, 4);

    std::string path = pathOf(key.hash, newId);
    FileType file = openFile(path.c_str(), true);
    if (!file) return false;
    FileSink sink(file);
    sink.write(header, kHeaderSize);
    sink.write(name, key.name.size());
    sink.write(crcData, 4);
    RedisSerializer::write(sink, value);
    sink.flush();
    file.close();
    // errors of close() are not reported: so we check the size
    size_t expected = kHeaderSize + key.name.size() + 4 + counter.size;
    if (sink.failed || !hasSize(path.c_str(), expected)) {
      fs.remove(path.c_str());
      return false;
    }
    value.storageId = newId;
    if (oldId != 0) fs.remove(pathOf(key.hash, oldId).c_str());
    return true;
  }

  bool remove(const StoredKey& key, uint16_t id) override {
    // an outdated version must be deleted first: otherwise it would be valid
    // again
    return removeFile(pathOf(key.hash, otherId(id))) &&
           removeFile(pathOf(key.hash, id));
  }

  /// Number of files which could not be read by begin()
  int invalidFiles() const { return invalid; }

 protected:
  static constexpr uint8_t kVersion = 1;
  static constexpr size_t kHeaderSize = 40;
  static constexpr int kMaxSlots = 100;

  /// Entry of the file index: hash of the key, version and number of the file
  struct Entry {
    uint32_t hash = 0;
    uint32_t sequence = 0;
    uint16_t id = 0;

    int slot() const { return (id - 1) / 2; }
    bool operator<(const Entry& other) const {
      if (hash != other.hash) return hash < other.hash;
      if (slot() != other.slot()) return slot() < other.slot();
      return sequence < other.sequence;
    }
  };

  TFileSystem& fs;
  std::string directory;
  uint32_t sequence = 0;
  int invalid = 0;

  /// Opens a file with a file system which supports mode strings (e.g. fs::FS)
  template <typename F>
  static auto openIn(F& fs, const char* path, bool write, int)
      -> decltype(fs.open(path, "r")) {
    return fs.open(path, write ? "w" : "r");
  }
#if REDIS_HAS_FILE_MODES
  /// Opens a file with the SD API modes
  template <typename F>
  static auto openIn(F& fs, const char* path, bool write, long)
      -> decltype(fs.open(path, FILE_READ)) {
    if (!write) return fs.open(path, FILE_READ);
    // FILE_WRITE might append
    if (fs.exists(path)) fs.remove(path);
    return fs.open(path, FILE_WRITE);
  }
#endif

  // If there is no matching openIn(): include the header of your file system
  // (e.g. SD.h) before this file
  using FileType =
      decltype(openIn(std::declval<TFileSystem&>(), "", false, 0));

  FileType openFile(const char* path, bool write) {
    return openIn(fs, path, write, 0);
  }

  /// Determines the size and checksum of the data
  struct Counter {
    size_t size = 0;
    uint32_t crc = 0;
    void write(const uint8_t* data, size_t len) {
      size += len;
      crc = RedisSerializer::crc32(crc, data, len);
    }
  };

  /// Collects small writes
  struct FileSink {
    explicit FileSink(FileType& file) : file(file) {}
    FileType& file;
    uint8_t buffer[128];
    size_t used = 0;
    bool failed = false;

    void write(const uint8_t* data, size_t len) {
      if (used + len > sizeof(buffer)) flush();
      if (len > sizeof(buffer)) return writeFile(data, len);
      if (len > 0) memcpy(buffer + used, data, len);
      used += len;
    }
    void flush() {
      writeFile(buffer, used);
      used = 0;
    }
    void writeFile(const uint8_t* data, size_t len) {
      if (len > 0 && !failed && (size_t)file.write(data, len) != len) {
        failed = true;
      }
    }
  };

  /// Reads the content of a file and calculates the checksum
  struct FileSource {
    FileSource(FileType& file, size_t size) : open(size), file(file) {}
    size_t open;
    uint32_t crc = 0;
    FileType& file;

    bool read(uint8_t* data, size_t len) {
      if (len > open || !readAll(file, data, len)) return false;
      open -= len;
      crc = RedisSerializer::crc32(crc, data, len);
      return true;
    }
  };

  static bool readAll(FileType& file, uint8_t* data, size_t len) {
    while (len > 0) {
      int n = (int)file.read(data, len > 4096 ? 4096 : len);
      if (n <= 0) return false;
      data += n;
      len -= (size_t)n;
    }
    return true;
  }

  static bool readHeader(FileType& file, RedisRecord& record) {
    uint8_t header[kHeaderSize];
    if (!readAll(file, header, kHeaderSize) ||
        memcmp(header, "TRDB", 4) != 0 || header[4] != kVersion ||
        header[5] == 0 || header[5] > (uint8_t)RedisType::ZSet) {
      return false;
    }
    record.type = (RedisType)header[5];
    record.sequence = (uint32_t)RedisSerializer::get(header + 8, 4);
    record.size = (uint32_t)RedisSerializer::get(header + 12, 4);
    record.crc = (uint32_t)RedisSerializer::get(header + 16, 4);
    record.unixExpires = RedisSerializer::get(header + 20, 8);
    record.remaining = RedisSerializer::get(header + 28, 8);
    size_t keySize = (size_t)RedisSerializer::get(header + 36, 4);
    size_t fileSize = (size_t)file.size();
    if (keySize > fileSize ||
        fileSize != kHeaderSize + keySize + 4 + record.size) {
      return false;  // incomplete
    }
    record.key.assign(keySize, 0);
    uint8_t crcData[4];
    if ((keySize > 0 && !readAll(file, (uint8_t*)&record.key[0], keySize)) ||
        !readAll(file, crcData, 4)) {
      return false;
    }
    uint32_t crc = RedisSerializer::crc32(0, header, kHeaderSize);
    crc = RedisSerializer::crc32(crc, (const uint8_t*)record.key.data(),
                                 keySize);
    return crc == (uint32_t)RedisSerializer::get(crcData, 4);
  }

  bool readFile(uint32_t hash, uint16_t id, RedisRecord& record,
                StoredValue& value) {
    FileType file = openFile(pathOf(hash, id).c_str(), false);
    if (!file) return false;
    bool ok = readHeader(file, record);
    if (ok) {
      record.id = id;
      value = StoredValue(record.type);
      FileSource source(file, record.size);
      ok = RedisSerializer::read(source, value) && source.crc == record.crc;
    }
    file.close();
    return ok;
  }

  /// After a power failure there might be 2 versions of a value: we use the
  /// newer one if it is valid
  void removeDuplicates(std::vector<Entry>& entries, Callback& callback) {
    std::sort(entries.begin(), entries.end());
    for (size_t j = 1; j < entries.size(); j++) {
      Entry &older = entries[j - 1], &newer = entries[j];
      if (older.hash != newer.hash || older.slot() != newer.slot()) continue;
      RedisRecord record;
      StoredValue value;
      if (readFile(newer.hash, newer.id, record, value)) {
        callback(record);
        fs.remove(pathOf(older.hash, older.id).c_str());
      } else if (readFile(older.hash, older.id, record, value)) {
        callback(record);
        invalid++;
      }
    }
  }

  static uint16_t otherId(uint16_t id) {
    return (uint16_t)(((id - 1) ^ 1) + 1);
  }

  /// Provides an unused record or 0
  uint16_t newRecord(uint32_t hash) {
    for (int slot = 0; slot < kMaxSlots; slot++) {
      uint16_t id = (uint16_t)(slot * 2 + 1);
      if (!fs.exists(pathOf(hash, id).c_str()) &&
          !fs.exists(pathOf(hash, otherId(id)).c_str())) {
        return id;
      }
    }
    return 0;
  }

  std::string pathOf(uint32_t hash, uint16_t id) const {
    static const char* digits = "0123456789ABCDEF";
    std::string result = directory;
    result += '/';
    for (int shift = 28; shift >= 0; shift -= 4) {
      result += digits[(hash >> shift) & 15];
    }
    int slot = (id - 1) / 2;
    result += '.';
    result += digits[slot / 10];
    result += digits[slot % 10];
    result += (id - 1) % 2 == 0 ? 'A' : 'B';
    return result;
  }

  /// Extracts the hash and id from the file name
  static bool parseName(const char* name, Entry& entry) {
    if (name == nullptr) return false;
    const char* slash = strrchr(name, '/');
    if (slash != nullptr) name = slash + 1;
    if (strlen(name) != 12 || name[8] != '.') return false;
    char* end = nullptr;
    entry.hash = (uint32_t)strtoul(name, &end, 16);
    char version = (char)toupper((unsigned char)name[11]);
    if (end != name + 8 || !isdigit((unsigned char)name[9]) ||
        !isdigit((unsigned char)name[10]) ||
        (version != 'A' && version != 'B')) {
      return false;
    }
    int slot = (name[9] - '0') * 10 + name[10] - '0';
    entry.id = (uint16_t)(slot * 2 + 1 + (version - 'A'));
    return true;
  }

  bool hasSize(const char* path, size_t expected) {
    FileType file = openFile(path, false);
    if (!file) return false;
    bool result = (size_t)file.size() == expected;
    file.close();
    return result;
  }

  bool removeFile(const std::string& path) {
    return !fs.exists(path.c_str()) || fs.remove(path.c_str());
  }
};

}  // namespace tinyredis
