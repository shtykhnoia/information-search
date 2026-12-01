#include "frequency_table.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <cerrno>
#include <limits.h>
#include <dirent.h>
#include <sys/stat.h>



bool read_tokens(FILE* input, FrequencyTable& frequencies) {
    char* line = nullptr;
    size_t capacity = 0;
    ssize_t length;
    bool ok = true;
    while ((length = getline(&line, &capacity, input)) >= 0) {
        while (length && (line[length - 1] == '\n' || line[length - 1] == '\r')) {
            line[--length] = '\0';
        }
        if (!length) {
            continue;
        }
        const bool invalid_token = std::memchr(line, '\0', length) || std::strchr(line, '\t');
        if (invalid_token || !frequencies.add(line)) {
            ok = false;
            break;
        }
    }
    std::free(line);
    return ok && std::feof(input) && !std::ferror(input);
}

bool is_text_file(const char* name) {
    const size_t length = std::strlen(name);
    return length >= 4 && std::strcmp(name + length - 4, ".txt") == 0;
}

bool read_directory(const char* path, FrequencyTable& frequencies) {
    DIR* dir = opendir(path);
    if (!dir) {
        return false;
    }
    bool ok = true;
    while (true) {
        errno = 0;
        const auto* entry = readdir(dir);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        if (!is_text_file(entry->d_name)) {
            continue;
        }
        char file[PATH_MAX];
        const int written = std::snprintf(file, sizeof(file), "%s/%s", path, entry->d_name);
        if (written < 0 || static_cast<size_t>(written) >= sizeof(file)) {
            std::fprintf(stderr, "Path too long: %s/%s\n", path, entry->d_name);
            ok = false;
            break;
        }
        struct stat info {};
        if (stat(file, &info) != 0) {
            std::perror(file);
            ok = false;
            break;
        }
        if (!S_ISREG(info.st_mode)) {
            continue;
        }
        FILE* input = std::fopen(file, "rb");
        if (!input) {
            std::perror(file);
            ok = false;
            break;
        }
        ok = read_tokens(input, frequencies);
        std::fclose(input);
        if (!ok) {
            std::fprintf(stderr, "Failed to read tokens: %s\n", file);
            break;
        }
    }
    closedir(dir);
    return ok;
}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::fputs("Usage: zipf <token directory>\n", stderr);
        return 1;
    }
    FrequencyTable frequencies;
    if (!read_directory(argv[1], frequencies) || !frequencies.print(stdout)) {
        std::fputs("Cannot produce a frequency table from the input directory\n", stderr);
        return 1;
    }
    return 0;
}
