#include "builder.h"
#include "manifest.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "Usage: index_builder <tokens> <output> [buffer MiB] [--stem] [--positions|--compress]\n");
        return 1;
    }
    unsigned long mib = 32;
    bool stemming = false;
    PostingFormat format = PostingFormat::Documents;
    for (int i = 3; i < argc; ++i) {
        if (std::strcmp(argv[i], "--stem") == 0) {
            stemming = true;
        } else if (std::strcmp(argv[i], "--positions") == 0) {
            format = PostingFormat::Positions;
        } else if (std::strcmp(argv[i], "--compress") == 0) {
            format = PostingFormat::Compressed;
        } else {
            char* end;
            mib = std::strtoul(argv[i], &end, 10);
            if (*end || mib < 1 || mib > 1024) {
                std::fprintf(stderr, "Invalid argument: %s\n", argv[i]);
                return 1;
            }
        }
    }
    try {
        build_index(argv[1], argv[2], mib * 1024 * 1024, stemming, format);
    } catch (const Error& error) {
        std::fprintf(stderr, "%s\n", error.message);
        return 1;
    }
    return 0;
}
