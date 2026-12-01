#include "tokenizer.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace fs = std::filesystem;

struct CorpusStats {
    std::size_t documents = 0;
    std::uintmax_t bytes = 0;
    std::uintmax_t tokens = 0;
    std::uintmax_t characters = 0;

    void count(const std::vector<std::string>& line_tokens) {
        tokens += line_tokens.size();
        for (const auto& token : line_tokens) {
            for (unsigned char byte : token) {
                if ((byte & 0xC0) != 0x80) {
                    ++characters;
                }
            }
        }
    }
};

void tokenize_file(const fs::path& path, std::ostream& output, CorpusStats* stats = nullptr) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("Cannot open input file: " + path.string());
    }

    std::size_t line_number = 0;
    try {
        std::string line;
        while (std::getline(input, line)) {
            ++line_number;
            if (line_number == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
                line.erase(0, 3);
            }
            const auto tokens = tokenize(line);
            for (const auto& token : tokens) {
                output << token << '\n';
            }
            if (!output) {
                throw std::runtime_error("cannot write output");
            }
            if (stats) {
                stats->count(tokens);
            }
        }
        if (!input.eof()) {
            throw std::runtime_error("cannot read input file");
        }
        output.flush();
        if (!output) {
            throw std::runtime_error("cannot write output");
        }
    } catch (const std::exception& error) {
        throw std::runtime_error(path.string() + ": line " + std::to_string(line_number) + ": " + error.what());
    }
}

void write_stats(const fs::path& path, const CorpusStats& counts, double seconds) {
    const double mean = counts.tokens ? static_cast<double>(counts.characters) / counts.tokens : 0;
    std::ofstream stats(path);
    stats << "{\"seconds\":" << seconds
          << ",\"total\":{\"documents\":" << counts.documents
          << ",\"bytes\":" << counts.bytes
          << ",\"tokens\":" << counts.tokens
          << ",\"characters\":" << counts.characters
          << ",\"mean_length\":" << mean << "}}\n";
    stats.close();
    if (!stats) {
        throw std::runtime_error("Cannot write corpus statistics");
    }
}

void process_corpus(const fs::path& source, const fs::path& target) {
    if (!fs::is_directory(source) || !fs::create_directory(target)) {
        throw std::runtime_error("Expected an input directory and a new output directory");
    }
    CorpusStats counts;
    const auto start = std::chrono::steady_clock::now();
    for (const auto& entry : fs::directory_iterator(source)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".txt") {
            continue;
        }
        std::ofstream output(target / entry.path().filename(), std::ios::binary);
        if (!output) {
            throw std::runtime_error("Cannot create token file");
        }
        tokenize_file(entry.path(), output, &counts);
        ++counts.documents;
        counts.bytes += entry.file_size();
    }
    if (!counts.documents) {
        throw std::runtime_error("Corpus contains no text files");
    }
    if (fs::exists(source / "manifest.jsonl")) {
        fs::copy_file(source / "manifest.jsonl", target / "manifest.jsonl");
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    write_stats(target / "stats.json", counts, seconds);
    std::cout << "Processed " << counts.documents << " files, " << counts.tokens << " tokens\n";
}

int main(int argc, char* argv[]) {
    try {
        if (argc == 2) {
            tokenize_file(argv[1], std::cout);
        } else if (argc == 4 && std::string_view(argv[1]) == "--corpus") {
            process_corpus(argv[2], argv[3]);
        } else {
            std::cerr << "Usage: tokenizer <UTF-8 text file> | --corpus <input dir> <new output dir>\n";
            return 1;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
