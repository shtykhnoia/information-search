#include "builder.h"
#include "manifest.h"
#include "stemmer.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <utility>

namespace {

struct Posting {
    const char* term;
    std::uint32_t document;
    std::uint32_t position;
};

int compare_postings(const Posting& left, const Posting& right) {
    const int order = std::strcmp(left.term, right.term);
    if (order != 0) return order;
    if (left.document != right.document) return left.document < right.document ? -1 : 1;
    return left.position < right.position ? -1 : left.position > right.position ? 1 : 0;
}

int compare_for_qsort(const void* left, const void* right) {
    return compare_postings(*static_cast<const Posting*>(left), *static_cast<const Posting*>(right));
}

std::size_t character_count(const char* term) {
    std::size_t characters = 0;
    for (const auto* byte = reinterpret_cast<const unsigned char*>(term); *byte; ++byte) {
        if ((*byte & 0xC0) != 0x80) ++characters;
    }
    return characters;
}

File open_file(const char* directory, const char* name, const char* mode) {
    char path[4096];
    const int length = std::snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(path)) throw Error{"File path is too long"};
    File file = File::open(path, mode);
    if (!file) throw system_error("Cannot open", path);
    return file;
}

void write_posting(FILE* run, const Posting& posting) {
    const std::size_t length = std::strlen(posting.term);
    write_number(run, length, 4);
    write_number(run, posting.document, 4);
    write_number(run, posting.position, 4);
    write_bytes(run, posting.term, length);
}

class RunReader {
public:
    explicit RunReader(File& run) : run(run) {
    }

    bool next() {
        available = read_next();
        return available;
    }

    bool has_current() const {
        return available;
    }

    const Posting& current() const {
        return posting;
    }

private:
    bool read_next() {
        unsigned char header[12];
        const std::size_t read = std::fread(header, 1, sizeof(header), run.get());
        if (read == 0 && std::feof(run.get())) return false;
        if (read != sizeof(header)) throw Error{"Cannot read a sorted run"};
        const auto length = static_cast<std::size_t>(decode_number(header, 4));
        posting.document = static_cast<std::uint32_t>(decode_number(header + 4, 4));
        posting.position = static_cast<std::uint32_t>(decode_number(header + 8, 4));
        read_bytes(run.get(), term.reserve(length + 1), length);
        term.text[length] = '\0';
        posting.term = term.text;
        return true;
    }

    File& run;
    Line term;
    Posting posting;
    bool available = false;
};

File merge_runs(File left, File right) {
    File result = File::temporary();
    if (!result) throw Error{"Cannot create a temporary run"};
    RunReader from_left(left);
    RunReader from_right(right);
    bool has_left = from_left.next();
    bool has_right = from_right.next();
    while (has_left && has_right) {
        const int order = compare_postings(from_left.current(), from_right.current());
        if (order <= 0) {
            write_posting(result.get(), from_left.current());
            has_left = from_left.next();
        } else {
            write_posting(result.get(), from_right.current());
        }
        if (order >= 0) has_right = from_right.next();
    }
    while (has_left) {
        write_posting(result.get(), from_left.current());
        has_left = from_left.next();
    }
    while (has_right) {
        write_posting(result.get(), from_right.current());
        has_right = from_right.next();
    }
    result.rewind();
    return result;
}

class SortedRuns {
public:
    void add(File run) {
        for (auto& level : levels) {
            if (!level) {
                level = std::move(run);
                return;
            }
            run = merge_runs(std::move(level), std::move(run));
        }
        throw Error{"Too many sorted runs"};
    }

    File finish() {
        File result;
        for (auto& level : levels) {
            if (!level) continue;
            result = result ? merge_runs(std::move(result), std::move(level)) : std::move(level);
        }
        if (!result) throw Error{"There are no tokens to index"};
        return result;
    }

private:
    File levels[64];
};

class SortBuffer {
public:
    explicit SortBuffer(std::size_t bytes)
        : text_size(bytes / 2), max_postings((bytes - bytes / 2) / sizeof(Posting)),
          text(static_cast<char*>(std::malloc(text_size))),
          postings(static_cast<Posting*>(std::malloc(max_postings * sizeof(Posting)))) {
        if (!text || !postings) {
            std::free(text);
            std::free(postings);
            throw Error{"Cannot allocate sorting buffer"};
        }
    }

    SortBuffer(const SortBuffer&) = delete;
    SortBuffer& operator=(const SortBuffer&) = delete;
    ~SortBuffer() {
        std::free(text);
        std::free(postings);
    }

    void add(const char* term, std::size_t length, std::uint32_t document, std::uint32_t position) {
        const std::size_t bytes = length + 1;
        if (bytes > text_size) throw Error{"Token exceeds sorting buffer"};
        if (count == max_postings || bytes > text_size - text_used) spill();
        std::memcpy(text + text_used, term, bytes);
        postings[count++] = {text + text_used, document, position};
        text_used += bytes;
    }

    File finish() {
        if (count) spill();
        return runs.finish();
    }

private:
    void spill() {
        std::qsort(postings, count, sizeof(Posting), compare_for_qsort);
        File run = File::temporary();
        if (!run) throw Error{"Cannot create a temporary run"};
        for (std::size_t i = 0; i < count; ++i) {
            if (i == 0 || compare_postings(postings[i - 1], postings[i]) != 0) {
                write_posting(run.get(), postings[i]);
            }
        }
        run.rewind();
        runs.add(std::move(run));
        text_used = 0;
        count = 0;
    }

    const std::size_t text_size;
    const std::size_t max_postings;
    char* text;
    Posting* postings;
    std::size_t text_used = 0;
    std::size_t count = 0;
    SortedRuns runs;
};

void read_corpus(File& manifest, const char* corpus, IndexVersion version, SortBuffer& buffer,
                 File& forward_index, File& forward_offsets, IndexStats& stats) {
    Line line;
    Line token;
    Line record;
    while (line.read(manifest.get())) {
        if (stats.documents == UINT32_MAX) throw Error{"Too many documents"};
        const Document entry = read_document(line.text, record.reserve(line.length + 1));
        File source = open_file(corpus, entry.filename, "rb");
        write_number(forward_offsets.get(), forward_index.position(), 8);
        write_string(forward_index.get(), entry.title);
        write_string(forward_index.get(), entry.url);
        std::uint32_t position = 0;
        while (token.read(source.get())) {
            if (token.length == 0) continue;
            if (token.has_embedded_nul() || std::strchr(token.text, '\t')) throw Error{"Invalid token file"};
            if (version.stemming) stem(token.text);
            if (version.format != PostingFormat::Documents) {
                if (position == UINT32_MAX) throw Error{"Too many tokens in document"};
                ++position;
            }
            buffer.add(token.text, std::strlen(token.text), stats.documents, position);
            ++stats.tokens;
        }
        ++stats.documents;
    }
    forward_index.flush();
    forward_offsets.flush();
}

void write_positions_end(File& postings, PostingFormat format) {
    write_coordinate(postings.get(), 0, format);
}

std::uint32_t write_term_list(File& postings, RunReader& reader, const char* term, PostingFormat format) {
    const bool compressed = format == PostingFormat::Compressed;
    const bool with_positions = format != PostingFormat::Documents;
    std::uint32_t documents = 0;
    std::uint32_t last_document = 0;
    std::uint32_t last_position = 0;
    do {
        const Posting& posting = reader.current();
        if (documents == 0 || posting.document != last_document) {
            if (with_positions && documents > 0) write_positions_end(postings, format);
            write_coordinate(postings.get(), compressed ? posting.document - last_document : posting.document,
                             format);
            last_document = posting.document;
            last_position = 0;
            ++documents;
        }
        if (with_positions) {
            write_coordinate(postings.get(),
                             compressed ? posting.position - last_position : posting.position, format);
            last_position = posting.position;
        }
    } while (reader.next() && std::strcmp(reader.current().term, term) == 0);
    if (with_positions) write_positions_end(postings, format);
    return documents;
}

void write_term_lists(File& sorted, const char* output, PostingFormat format, IndexStats& stats) {
    File dictionary = open_file(output, terms_file, "wb");
    File term_offsets = open_file(output, term_offsets_file, "wb");
    File postings = open_file(output, postings_file, "wb");
    write_signature(dictionary.get(), "TRM", '1');
    write_signature(term_offsets.get(), "TOF", '1');
    write_signature(postings.get(), "PST", postings_digit(format));
    std::uint64_t characters = 0;
    RunReader reader(sorted);
    Line term;
    reader.next();
    while (reader.has_current()) {
        term.assign(reader.current().term);
        const std::uint64_t list_offset = postings.position();
        write_number(term_offsets.get(), dictionary.position(), 8);
        write_string(dictionary.get(), term.text);
        const std::uint32_t documents = write_term_list(postings, reader, term.text, format);
        write_number(dictionary.get(), list_offset, 8);
        write_number(dictionary.get(), documents, 4);
        ++stats.terms;
        stats.pairs += documents;
        characters += character_count(term.text);
    }
    dictionary.flush();
    term_offsets.flush();
    postings.flush();
    stats.mean_term_length = static_cast<double>(characters) / stats.terms;
}

void write_metadata(const char* output, IndexVersion version, const IndexStats& stats) {
    File metadata = open_file(output, index_file, "wb");
    write_signature(metadata.get(), "IDX", metadata_digit(version));
    write_number(metadata.get(), stats.documents, 4);
    write_number(metadata.get(), stats.terms, 8);
    write_number(metadata.get(), stats.pairs, 8);
    metadata.flush();
}

}

IndexStats build_index(const char* corpus, const char* output, std::size_t buffer_bytes,
                       IndexVersion version) {
    if (buffer_bytes < 2 * sizeof(Posting)) throw Error{"Sorting buffer is too small"};
    const auto start = std::chrono::steady_clock::now();
    File manifest = open_file(corpus, "manifest.jsonl", "rb");
    if (mkdir(output, 0755) != 0) throw system_error("Cannot create a new output directory", output);
    File forward_index = open_file(output, documents_file, "wb");
    File forward_offsets = open_file(output, document_offsets_file, "wb");
    write_signature(forward_index.get(), "DOC", '1');
    write_signature(forward_offsets.get(), "DOF", '1');

    SortBuffer buffer(buffer_bytes);
    IndexStats stats;
    read_corpus(manifest, corpus, version, buffer, forward_index, forward_offsets, stats);
    File sorted = buffer.finish();
    write_term_lists(sorted, output, version.format, stats);
    write_metadata(output, version, stats);
    stats.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    return stats;
}
