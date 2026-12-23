#include "builder.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int usage() {
    std::fputs("Usage: index_builder <tokens> <output> [buffer MiB] [--stem] [--positions|--compress]\n",
               stderr);
    return 1;
}

bool parse_buffer_size(const char* argument, unsigned long& mib) {
    char* end;
    mib = std::strtoul(argument, &end, 10);
    return *end == '\0' && mib >= 1 && mib <= 1024;
}

}

int main(int argc, char** argv) {
    if (argc < 3) return usage();
    unsigned long mib = 32;
    IndexVersion version;
    for (int i = 3; i < argc; ++i) {
        const char* argument = argv[i];
        if (std::strcmp(argument, "--stem") == 0) {
            version.stemming = true;
        } else if (std::strcmp(argument, "--positions") == 0) {
            version.format = PostingFormat::Positions;
        } else if (std::strcmp(argument, "--compress") == 0) {
            version.format = PostingFormat::Compressed;
        } else if (!parse_buffer_size(argument, mib)) {
            std::fprintf(stderr, "Invalid argument: %s\n", argument);
            return 1;
        }
    }
    try {
        const IndexStats stats = build_index(argv[1], argv[2], mib * 1024 * 1024, version);
        std::printf("Documents: %u\nTokens: %llu\nTerms: %llu\nPostings: %llu\n"
                    "Mean term length: %.3f\nSeconds: %.3f\n",
                    stats.documents, static_cast<unsigned long long>(stats.tokens),
                    static_cast<unsigned long long>(stats.terms),
                    static_cast<unsigned long long>(stats.pairs), stats.mean_term_length, stats.seconds);
    } catch (const Error& error) {
        std::fprintf(stderr, "%s\n", error.message);
        return 1;
    }
    return 0;
}
