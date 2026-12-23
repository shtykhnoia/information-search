#include "frequency_table.h"
#include "io.h"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>

namespace {

bool is_text_file(const char* name) {
    const std::size_t length = std::strlen(name);
    return length >= 4 && std::strcmp(name + length - 4, ".txt") == 0;
}

bool read_tokens(FILE* input, FrequencyTable& frequencies) {
    Line line;
    while (line.read(input)) {
        if (line.length == 0) continue;
        if (line.has_embedded_nul() || std::strchr(line.text, '\t')) return false;
        if (!frequencies.add(line.text)) return false;
    }
    return true;
}

bool read_entry(const char* directory, const char* name, FrequencyTable& frequencies) {
    char path[PATH_MAX];
    const int length = std::snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(path)) {
        std::fprintf(stderr, "Path too long: %s/%s\n", directory, name);
        return false;
    }
    struct stat info {};
    if (stat(path, &info) != 0) {
        std::fprintf(stderr, "Cannot read %s: %s\n", path, std::strerror(errno));
        return false;
    }
    if (!S_ISREG(info.st_mode)) return true;
    File file = File::open(path, "rb");
    if (!file) {
        std::fprintf(stderr, "Cannot open %s: %s\n", path, std::strerror(errno));
        return false;
    }
    if (!read_tokens(file.get(), frequencies)) {
        std::fprintf(stderr, "Failed to read tokens: %s\n", path);
        return false;
    }
    return true;
}

bool read_directory(const char* path, FrequencyTable& frequencies) {
    DIR* directory = opendir(path);
    if (!directory) return false;
    bool ok = true;
    while (ok) {
        errno = 0;
        const dirent* entry = readdir(directory);
        if (!entry) {
            ok = errno == 0;
            break;
        }
        if (is_text_file(entry->d_name)) ok = read_entry(path, entry->d_name, frequencies);
    }
    closedir(directory);
    return ok;
}

}

int main(int argc, char* argv[]) {
    if (argc != 2) {
        std::fputs("Usage: zipf <token directory>\n", stderr);
        return 1;
    }
    try {
        FrequencyTable frequencies;
        if (!read_directory(argv[1], frequencies) || !frequencies.print(stdout)) {
            std::fputs("Cannot produce a frequency table from the input directory\n", stderr);
            return 1;
        }
    } catch (const Error& error) {
        std::fprintf(stderr, "%s\n", error.message);
        return 1;
    }
    return 0;
}
