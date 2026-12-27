#pragma once
// In-memory file system with the FS API (mode strings), which can simulate
// write errors, damaged files and power failures
#include <string.h>

#include <map>
#include <memory>
#include <string>
#include <vector>

class MemoryFileSystem;

class MemoryFile {
 public:
  operator bool() const { return isOpen; }
  bool isDirectory() const { return isDir; }
  const char* name() const { return fileName.c_str(); }
  size_t size() const { return data ? data->size() : 0; }
  size_t read(uint8_t* out, size_t len);
  size_t write(const uint8_t* in, size_t len);
  void close() { isOpen = false; }
  MemoryFile openNextFile();

  bool isOpen = false;
  bool isDir = false;
  std::string fileName;
  std::shared_ptr<std::string> data;
  size_t pos = 0;
  std::vector<std::string> list;
  MemoryFileSystem* fs = nullptr;
};

class MemoryFileSystem {
 public:
  MemoryFile open(const char* path, const char* mode) {
    MemoryFile result;
    result.fs = this;
    result.fileName = path;
    opened++;
    if (directories.count(path) > 0) {
      result.isOpen = result.isDir = true;
      for (auto& file : files) result.list.push_back(file.first);
      return result;
    }
    if (mode[0] == 'w') {
      if (failWrites) return result;
      result.data = std::make_shared<std::string>();
      if (isPowered()) files[path] = result.data;
      written++;
    } else {
      auto it = files.find(path);
      if (it == files.end() || failReads) return result;
      result.data = it->second;
    }
    result.isOpen = true;
    return result;
  }
  bool exists(const char* path) {
    return files.count(path) > 0 || directories.count(path) > 0;
  }
  bool remove(const char* path) {
    if (failWrites || files.count(path) == 0) return false;
    if (isPowered()) files.erase(path);
    return true;
  }
  bool mkdir(const char* path) {
    if (failWrites) return false;
    directories[path] = true;
    return true;
  }

  /// Counts the changes: nothing is written any more after a power failure
  bool isPowered() {
    changes++;
    return powerLimit < 0 || changes <= powerLimit;
  }
  bool hasPowerFailed() const { return powerLimit >= 0 && changes > powerLimit; }

  std::map<std::string, std::shared_ptr<std::string>> files;
  std::map<std::string, bool> directories;
  bool failReads = false;
  bool failWrites = false;
  long spaceLimit = -1;  // number of bytes which can be written
  long powerLimit = -1;  // number of changes until the power fails
  long changes = 0;
  int opened = 0;
  int written = 0;
};

inline size_t MemoryFile::read(uint8_t* out, size_t len) {
  if (!data || pos >= data->size()) return 0;
  if (len > data->size() - pos) len = data->size() - pos;
  memcpy(out, data->data() + pos, len);
  pos += len;
  return len;
}

inline size_t MemoryFile::write(const uint8_t* in, size_t len) {
  if (fs->failWrites) return 0;
  size_t n = len;
  if (fs->spaceLimit >= 0) {
    if ((long)n > fs->spaceLimit) n = (size_t)fs->spaceLimit;
    fs->spaceLimit -= (long)n;
  }
  bool before = fs->hasPowerFailed();
  if (fs->isPowered()) {
    data->append((const char*)in, n);
  } else if (!before) {
    data->append((const char*)in, n / 2);  // the power fails while writing
  }
  return n;
}

inline MemoryFile MemoryFile::openNextFile() {
  if (pos >= list.size()) return MemoryFile();
  return fs->open(list[pos++].c_str(), "r");
}
