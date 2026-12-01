#include "builder.h"
#include "stemmer.h"
#include "manifest.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

namespace {

struct File {
    FILE* handle;

    explicit File(FILE* file) : handle(file) {
        if (!handle) {
            throw Error{"Cannot open file"};
        }
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { std::fclose(handle); }
};

struct Line {
    char* text = nullptr;
    size_t capacity = 0;

    Line() = default;
    Line(const Line&) = delete;
    ~Line() { std::free(text); }
};

void write_bytes(FILE* file, const void* data, size_t length) {
    if (std::fwrite(data, 1, length, file) != length) {
        throw Error{"Cannot write index"};
    }
}

void write_number(FILE* file, uint64_t number, unsigned width) {
    unsigned char bytes[8];
    for (unsigned i = 0; i < width; ++i) {
        bytes[i] = static_cast<unsigned char>(number);
        number >>= 8;
    }
    write_bytes(file, bytes, width);
}

uint64_t offset(FILE* file) {
    const auto position = ftello(file);
    if (position < 0) {
        throw Error{"Cannot get file position"};
    }
    return position;
}

void flush(FILE* file) {
    if (std::fflush(file) != 0) {
        throw Error{"Cannot flush index"};
    }
}

FILE* open_file(const char* directory, const char* name, const char* mode) {
    char path[4096];
    const int length = std::snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(path)) {
        throw Error{"File path is too long"};
    }
    FILE* file = std::fopen(path, mode);
    if (!file) {
        std::perror(path);
        throw Error{"Cannot open corpus or index file"};
    }
    return file;
}

struct Posting {
    const char* term;
    uint32_t document;
    uint32_t position;
};

int compare_postings(const Posting& left, const Posting& right) {
    const int order = std::strcmp(left.term, right.term);
    if (order) return order;
    if (left.document != right.document) return left.document < right.document ? -1 : 1;
    return (left.position > right.position) - (left.position < right.position);
}

int compare_for_sort(const void* left, const void* right) {
    return compare_postings(*static_cast<const Posting*>(left),
                            *static_cast<const Posting*>(right));
}

void write_posting(FILE* file, const Posting& posting) {
    const auto length = static_cast<uint32_t>(std::strlen(posting.term));
    write_bytes(file, &length, sizeof(length));
    write_bytes(file, &posting.document, sizeof(posting.document));
    write_bytes(file, &posting.position, sizeof(posting.position));
    write_bytes(file, posting.term, length);
}

bool read_posting(FILE* file, Line& line, Posting& posting) {
    uint32_t length;
    const size_t read = std::fread(&length, 1, sizeof(length), file);
    if (read == 0 && std::feof(file)) {
        return false;
    }
    if (read != sizeof(length) ||
        std::fread(&posting.document, sizeof(posting.document), 1, file) != 1 ||
        std::fread(&posting.position, sizeof(posting.position), 1, file) != 1) {
        throw Error{"Cannot read a sorted run"};
    }
    if (line.capacity <= length) {
        char* text = static_cast<char*>(std::realloc(line.text, static_cast<size_t>(length) + 1));
        if (!text) throw Error{"Cannot allocate a token"};
        line.text = text;
        line.capacity = static_cast<size_t>(length) + 1;
    }
    if (std::fread(line.text, 1, length, file) != length) {
        throw Error{"Cannot read a sorted run"};
    }
    line.text[length] = '\0';
    posting.term = line.text;
    return true;
}

void rewind_run(FILE* file) {
    flush(file);
    if (fseeko(file, 0, SEEK_SET) != 0) throw Error{"Cannot rewind a sorted run"};
}

void merge_runs(FILE* left, FILE* right, FILE* result) {
    Line left_line, right_line;
    Posting a, b;
    bool has_a = read_posting(left, left_line, a);
    bool has_b = read_posting(right, right_line, b);
    while (has_a && has_b) {
        const int order = compare_postings(a, b);
        write_posting(result, order <= 0 ? a : b);
        if (order <= 0) has_a = read_posting(left, left_line, a);
        if (order >= 0) has_b = read_posting(right, right_line, b);
    }
    while (has_a) {
        write_posting(result, a);
        has_a = read_posting(left, left_line, a);
    }
    while (has_b) {
        write_posting(result, b);
        has_b = read_posting(right, right_line, b);
    }
    rewind_run(result);
}

class SortedRuns {
public:
    ~SortedRuns() {
        for (auto* run : levels) {
            if (run) std::fclose(run);
        }
    }

    void add(FILE* run) {
        for (auto& level : levels) {
            if (!level) {
                level = run;
                return;
            }
            File left(level);
            level = nullptr;
            File right(run);
            FILE* merged = std::tmpfile();
            if (!merged) throw Error{"Cannot create a temporary run"};
            try {
                merge_runs(left.handle, right.handle, merged);
            } catch (...) {
                std::fclose(merged);
                throw;
            }
            run = merged;
        }
        std::fclose(run);
        throw Error{"Too many sorted runs"};
    }

    FILE* finish() {
        for (auto& level : levels) {
            if (!level) continue;
            FILE* result = level;
            level = nullptr;
            for (auto& other : levels) {
                if (!other) continue;
                File left(result);
                File right(other);
                other = nullptr;
                result = std::tmpfile();
                if (!result) throw Error{"Cannot create a temporary run"};
                try {
                    merge_runs(left.handle, right.handle, result);
                } catch (...) {
                    std::fclose(result);
                    throw;
                }
            }
            return result;
        }
        throw Error{"There are no tokens to index"};
    }

private:
    FILE* levels[64]{};
};

class PostingBuffer {
public:
    explicit PostingBuffer(size_t bytes)
        : storage_size(bytes / 2), max_postings((bytes - storage_size) / sizeof(Posting)),
          storage(static_cast<char*>(std::malloc(storage_size))),
          postings(static_cast<Posting*>(std::malloc(max_postings * sizeof(Posting)))) {
        if (!storage || !postings) {
            std::free(storage);
            std::free(postings);
            throw Error{"Cannot allocate sorting buffer"};
        }
    }

    ~PostingBuffer() {
        std::free(storage);
        std::free(postings);
    }

    void add(const char* term, size_t length, uint32_t document, uint32_t position) {
        const size_t bytes = length + 1;
        if (bytes > storage_size) throw Error{"Token exceeds sorting buffer"};
        if (count == max_postings || bytes > storage_size - used) spill();
        std::memcpy(storage + used, term, bytes);
        postings[count++] = {storage + used, document, position};
        used += bytes;
    }

    FILE* finish() {
        if (count) spill();
        return runs.finish();
    }

private:
    void spill() {
        std::qsort(postings, count, sizeof(Posting), compare_for_sort);
        FILE* run = std::tmpfile();
        if (!run) throw Error{"Cannot create a temporary run"};
        try {
            for (size_t i = 0; i < count; ++i) {
                if (i == 0 || compare_postings(postings[i - 1], postings[i]) != 0) {
                    write_posting(run, postings[i]);
                }
            }
            rewind_run(run);
        } catch (...) {
            std::fclose(run);
            throw;
        }
        runs.add(run);
        used = 0;
        count = 0;
    }

    const size_t storage_size;
    const size_t max_postings;
    char* storage;
    Posting* postings;
    size_t used = 0;
    size_t count = 0;
    SortedRuns runs;
};

void write_string(FILE* file, const char* text) {
    const size_t length = std::strlen(text);
    if (length > UINT32_MAX) throw Error{"Index string is too long"};
    write_number(file, length, 4);
    write_bytes(file, text, length);
}

size_t character_count(const char* term) {
    size_t characters = 0;
    for (const auto* byte = reinterpret_cast<const unsigned char*>(term); *byte; ++byte) {
        if ((*byte & 0xC0) != 0x80) ++characters;
    }
    return characters;
}

}

void write_coordinate(FILE* file, uint32_t value, PostingFormat format) {
    if (format != PostingFormat::Compressed) {
        write_number(file, value, 4);
        return;
    }
    while (value >= 128) {
        if (std::fputc((value & 127) | 128, file) == EOF) throw Error{"Cannot write coordinate"};
        value >>= 7;
    }
    if (std::fputc(value, file) == EOF) throw Error{"Cannot write coordinate"};
}

void build_index(const char* corpus, const char* output, size_t buffer_bytes,
                 bool stemming, PostingFormat format) {
    if (buffer_bytes < 2 * sizeof(Posting)) {
        throw Error{"Sorting buffer is too small"};
    }
    const auto start = std::chrono::steady_clock::now();
    const File manifest(open_file(corpus, "manifest.jsonl", "rb"));
    if (mkdir(output, 0755) != 0) {
        std::perror(output);
        throw Error{"Expected a new output directory"};
    }
    const File documents(open_file(output, "documents.bin", "wb"));
    const File document_offsets(open_file(output, "document_offsets.bin", "wb"));
    write_bytes(documents.handle, "DOC1", 4);
    write_bytes(document_offsets.handle, "DOF1", 4);

    PostingBuffer buffer(buffer_bytes);
    Line manifest_line, token;
    uint32_t document_id = 0;
    uint64_t tokens = 0;
    ssize_t size;
    while ((size = getline(&manifest_line.text, &manifest_line.capacity, manifest.handle)) >= 0) {
        if (document_id == UINT32_MAX) throw Error{"Too many documents"};
        Line strings;
        strings.text = static_cast<char*>(std::malloc(size + 1));
        if (!strings.text) throw Error{"Cannot allocate manifest record"};
        const Document doc = read_document(manifest_line.text, strings.text);
        const File source(open_file(corpus, doc.filename, "rb"));
        write_number(document_offsets.handle, offset(documents.handle), 8);
        write_string(documents.handle, doc.title);
        write_string(documents.handle, doc.url);
        ssize_t length;
        uint32_t position = 0;
        while ((length = getline(&token.text, &token.capacity, source.handle)) >= 0) {
            while (length && (token.text[length - 1] == '\n' || token.text[length - 1] == '\r')) {
                token.text[--length] = '\0';
            }
            if (!length) continue;
            if (std::memchr(token.text, '\0', length) || std::strchr(token.text, '\t')) {
                throw Error{"Invalid token file"};
            }
            if (stemming) {
                stem(token.text);
                length = std::strlen(token.text);
            }
            if (format != PostingFormat::Documents) {
                if (position == UINT32_MAX) throw Error{"Too many tokens in document"};
                ++position;
            }
            buffer.add(token.text, length, document_id, position);
            ++tokens;
        }
        if (!std::feof(source.handle)) throw Error{"Cannot read token file"};
        ++document_id;
    }
    if (!std::feof(manifest.handle)) throw Error{"Cannot read manifest"};
    flush(documents.handle);
    flush(document_offsets.handle);

    const File sorted(buffer.finish());
    const File dictionary(open_file(output, "terms.bin", "wb"));
    const File term_offsets(open_file(output, "term_offsets.bin", "wb"));
    const File postings(open_file(output, "postings.bin", "wb"));
    write_bytes(dictionary.handle, "TRM1", 4);
    write_bytes(term_offsets.handle, "TOF1", 4);
    const char* posting_signature = "PST1";
    if (format == PostingFormat::Positions) posting_signature = "PST2";
    if (format == PostingFormat::Compressed) posting_signature = "PST3";
    write_bytes(postings.handle, posting_signature, 4);

    Line current, next;
    Posting posting, following;
    uint64_t terms = 0;
    uint64_t characters = 0;
    uint64_t pairs = 0;
    bool has_posting = read_posting(sorted.handle, current, posting);
    while (has_posting) {
        const uint64_t start_offset = offset(postings.handle);
        uint32_t document_count = 1;
        write_coordinate(postings.handle, posting.document, format);
        uint32_t last_document = posting.document;
        uint32_t last_position = posting.position;
        if (format != PostingFormat::Documents) write_coordinate(postings.handle, last_position, format);
        bool has_next = read_posting(sorted.handle, next, following);
        while (has_next && std::strcmp(posting.term, following.term) == 0) {
            if (following.document != last_document) {
                if (format != PostingFormat::Documents) write_coordinate(postings.handle, 0, format);
                const auto id = format == PostingFormat::Compressed
                    ? following.document - last_document : following.document;
                write_coordinate(postings.handle, id, format);
                last_document = following.document;
                last_position = 0;
                ++document_count;
            }
            if (format != PostingFormat::Documents) {
                const auto position = format == PostingFormat::Compressed
                    ? following.position - last_position : following.position;
                write_coordinate(postings.handle, position, format);
                last_position = following.position;
            }
            has_next = read_posting(sorted.handle, next, following);
        }
        if (format != PostingFormat::Documents) write_coordinate(postings.handle, 0, format);
        write_number(term_offsets.handle, offset(dictionary.handle), 8);
        write_string(dictionary.handle, posting.term);
        write_number(dictionary.handle, start_offset, 8);
        write_number(dictionary.handle, document_count, 4);
        ++terms;
        characters += character_count(posting.term);
        pairs += document_count;
        char* saved_text = current.text;
        const size_t saved_capacity = current.capacity;
        current.text = next.text;
        current.capacity = next.capacity;
        next.text = saved_text;
        next.capacity = saved_capacity;
        if (has_next) posting = following;
        has_posting = has_next;
    }
    flush(dictionary.handle);
    flush(term_offsets.handle);
    flush(postings.handle);
    const File metadata(open_file(output, "index.bin", "wb"));
    char signature[] = "IDX1";
    signature[3] += 2 * static_cast<int>(format) + (stemming ? 1 : 0);
    write_bytes(metadata.handle, signature, 4);
    write_number(metadata.handle, document_id, 4);
    write_number(metadata.handle, terms, 8);
    write_number(metadata.handle, pairs, 8);
    flush(metadata.handle);

    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::printf("Documents: %u\nTokens: %llu\nTerms: %llu\nPostings: %llu\n"
                "Mean term length: %.3f\nSeconds: %.3f\n",
                document_id, static_cast<unsigned long long>(tokens),
                static_cast<unsigned long long>(terms), static_cast<unsigned long long>(pairs),
                static_cast<double>(characters) / terms, elapsed);
}
