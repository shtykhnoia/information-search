#pragma once

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits.h>
#include <sys/types.h>

struct Error {
    char message[PATH_MAX + 128];
};

inline Error system_error(const char* action, const char* path) {
    Error error{};
    std::snprintf(error.message, sizeof(error.message), "%s %s: %s", action, path, std::strerror(errno));
    return error;
}

inline std::uint64_t file_position(FILE* file) {
    const auto position = ftello(file);
    if (position < 0) throw Error{"Cannot get file position"};
    return static_cast<std::uint64_t>(position);
}

inline void read_bytes(FILE* file, void* data, std::size_t length) {
    auto* bytes = static_cast<unsigned char*>(data);
    for (std::size_t i = 0; i < length; ++i) {
        const int byte = getc_unlocked(file);
        if (byte == EOF) throw Error{"Incomplete file record"};
        bytes[i] = static_cast<unsigned char>(byte);
    }
}

inline void write_bytes(FILE* file, const void* data, std::size_t length) {
    if (std::fwrite(data, 1, length, file) != length) throw Error{"Cannot write to file"};
}

inline void file_seek(FILE* file, std::uint64_t position) {
    if (position > INT64_MAX || fseeko(file, static_cast<off_t>(position), SEEK_SET) != 0) {
        throw Error{"Cannot seek in file"};
    }
}

inline void file_skip(FILE* file, std::uint64_t bytes) {
    if (bytes > INT64_MAX || fseeko(file, static_cast<off_t>(bytes), SEEK_CUR) != 0) {
        throw Error{"Cannot seek in file"};
    }
}

class File {
public:
    File() = default;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&& other) noexcept : handle(other.handle) {
        other.handle = nullptr;
    }

    File& operator=(File&& other) noexcept {
        if (this != &other) {
            close();
            handle = other.handle;
            other.handle = nullptr;
        }
        return *this;
    }

    ~File() {
        close();
    }

    static File open(const char* path, const char* mode) {
        return File{std::fopen(path, mode)};
    }

    static File temporary() {
        return File{std::tmpfile()};
    }

    explicit operator bool() const {
        return handle != nullptr;
    }

    FILE* get() const {
        return handle;
    }

    std::uint64_t position() const {
        return file_position(handle);
    }

    void seek(std::uint64_t position) const {
        file_seek(handle, position);
    }

    void skip(std::uint64_t bytes) const {
        file_skip(handle, bytes);
    }

    void flush() const {
        if (std::fflush(handle) != 0) throw Error{"Cannot write index"};
    }

    void rewind() {
        flush();
        seek(0);
    }

private:
    explicit File(FILE* handle) : handle(handle) {
    }

    void close() {
        if (handle) std::fclose(handle);
        handle = nullptr;
    }

    FILE* handle = nullptr;
};

class Line {
public:
    Line() = default;
    Line(const Line&) = delete;
    Line& operator=(const Line&) = delete;
    Line(Line&& other) noexcept
        : text(other.text), length(other.length), capacity(other.capacity) {
        other.text = nullptr;
        other.length = 0;
        other.capacity = 0;
    }

    Line& operator=(Line&& other) noexcept {
        if (this != &other) {
            std::free(text);
            text = other.text;
            length = other.length;
            capacity = other.capacity;
            other.text = nullptr;
            other.length = 0;
            other.capacity = 0;
        }
        return *this;
    }

    ~Line() {
        std::free(text);
    }

    bool read(FILE* file) {
        const ssize_t read = getline(&text, &capacity, file);
        if (read < 0) {
            if (std::feof(file)) return false;
            throw Error{"Cannot read input file"};
        }
        length = static_cast<std::size_t>(read);
        while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r')) {
            text[--length] = '\0';
        }
        return true;
    }

    char* reserve(std::size_t bytes) {
        if (bytes > capacity) {
            const std::size_t requested = bytes > capacity * 2 ? bytes : capacity * 2;
            char* larger = static_cast<char*>(std::realloc(text, requested));
            if (!larger) throw Error{"Cannot allocate memory"};
            text = larger;
            capacity = requested;
        }
        return text;
    }

    void assign(const char* value) {
        const std::size_t bytes = std::strlen(value) + 1;
        std::memcpy(reserve(bytes), value, bytes);
        length = bytes - 1;
    }

    void append(const char* value) {
        const std::size_t bytes = std::strlen(value);
        std::memcpy(reserve(length + bytes + 1) + length, value, bytes);
        length += bytes;
        text[length] = '\0';
    }

    bool has_embedded_nul() const {
        return std::memchr(text, '\0', length) != nullptr;
    }

    char* text = nullptr;
    std::size_t length = 0;

private:
    std::size_t capacity = 0;
};

class Memory {
public:
    explicit Memory(std::size_t bytes) : bytes(bytes), data(std::malloc(bytes)) {
        if (!data && bytes) throw Error{"Cannot allocate memory"};
    }

    Memory(const Memory&) = delete;
    Memory& operator=(const Memory&) = delete;
    ~Memory() {
        std::free(data);
    }

    template <typename T>
    T* as() const {
        return static_cast<T*>(data);
    }

    const std::size_t bytes;

private:
    void* data;
};
