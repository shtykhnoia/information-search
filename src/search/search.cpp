#include "search.h"
#include "token_visit.h"
#include "stemmer.h"

#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits.h>

namespace {

FILE* open_index_file(const char* directory, const char* filename, const char* signature,
                      int* version = nullptr) {
    char path[PATH_MAX];
    const int length = std::snprintf(path, sizeof(path), "%s/%s", directory, filename);
    if (length < 0 || static_cast<size_t>(length) >= sizeof(path)) {
        throw SearchError{"Index path is too long"};
    }
    FILE* file = std::fopen(path, "rb");
    if (!file) throw SearchError{"Cannot open index file"};
    char actual[4];
    if (std::fread(actual, 1, sizeof(actual), file) == sizeof(actual)) {
        if (!version && std::memcmp(actual, signature, sizeof(actual)) == 0) return file;
        if (version && std::memcmp(actual, "IDX", 3) == 0 && actual[3] >= '1' && actual[3] <= '6') {
            *version = actual[3] - '1';
            return file;
        }
    }
    std::fclose(file);
    throw SearchError{"Unsupported index format"};
}

void seek(FILE* file, uint64_t position) {
    if (position > INT64_MAX || fseeko(file, static_cast<off_t>(position), SEEK_SET) != 0) {
        throw SearchError{"Invalid index offset"};
    }
}

void read(FILE* file, void* buffer, size_t length) {
    if (std::fread(buffer, 1, length, file) != length) {
        throw SearchError{"Incomplete index record"};
    }
}

uint64_t number(const unsigned char* bytes, unsigned width) {
    uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i) {
        value |= static_cast<uint64_t>(bytes[i]) << (8 * i);
    }
    return value;
}

uint64_t read_number(FILE* file, unsigned width) {
    unsigned char bytes[8];
    read(file, bytes, width);
    return number(bytes, width);
}

uint64_t record_offset(FILE* offsets, uint64_t index) {
    seek(offsets, 4 + index * 8);
    return read_number(offsets, 8);
}

char* read_string(FILE* file) {
    const auto length = read_number(file, 4);
    auto* text = static_cast<char*>(std::malloc(length + 1));
    if (!text) throw SearchError{"Cannot allocate index string"};
    if (std::fread(text, 1, length, file) != length) {
        std::free(text);
        throw SearchError{"Incomplete index string"};
    }
    text[length] = '\0';
    return text;
}

struct PostingList {
    uint64_t offset = 0;
    uint32_t remaining = 0;
    unsigned char bytes[1024];
    size_t position = 0;
    size_t length = 0;
    uint32_t document = 0;
    uint32_t frequency = 0;
    bool loaded = false;
    int format = 1;

    unsigned char read_byte(FILE* file) {
        if (position == length) {
            seek(file, offset);
            length = std::fread(bytes, 1, sizeof(bytes), file);
            if (!length) throw SearchError{"Incomplete posting list"};
            offset += length;
            position = 0;
        }
        return bytes[position++];
    }

    uint32_t read_value(FILE* file) {
        uint32_t value = 0;
        if (format != 3) {
            for (unsigned shift = 0; shift < 32; shift += 8) {
                value |= static_cast<uint32_t>(read_byte(file)) << shift;
            }
            return value;
        }
        for (unsigned shift = 0; shift <= 28; shift += 7) {
            const auto byte = read_byte(file);
            if (shift == 28 && byte > 15) throw SearchError{"Invalid compressed value"};
            value |= static_cast<uint32_t>(byte & 127) << shift;
            if (byte < 128) return value;
        }
        throw SearchError{"Invalid compressed value"};
    }

    bool peek(FILE* file, uint32_t& id) {
        if (!loaded) {
            if (!remaining) return false;
            const uint32_t value = read_value(file);
            if (format == 3 && value > UINT32_MAX - document) throw SearchError{"Invalid document gap"};
            document = format == 3 ? document + value : value;
            frequency = 1;
            if (format != 1) {
                frequency = 0;
                while (read_value(file)) ++frequency;
            }
            --remaining;
            loaded = true;
        }
        id = document;
        return true;
    }

    void advance() { loaded = false; }
};

void find_term(FILE* terms, FILE* term_offsets, uint64_t count, const char* token, PostingList& list) {
    uint64_t left = 0;
    uint64_t right = count;
    while (left < right) {
        const uint64_t middle = left + (right - left) / 2;
        seek(terms, record_offset(term_offsets, middle));
        char* candidate = read_string(terms);
        const int order = std::strcmp(token, candidate);
        std::free(candidate);

        if (order < 0) {
            right = middle;
        } else if (order > 0) {
            left = middle + 1;
        } else {
            list.offset = read_number(terms, 8);
            list.remaining = read_number(terms, 4);
            return;
        }
    }
}

enum class Kind { Term, And, Or, Not, Open, Close, End };
constexpr size_t max_parts = 128;
constexpr size_t words_per_block = 64;
constexpr size_t documents_per_block = words_per_block * 64;

struct Lexeme {
    Kind kind;
    const char* term;
};

struct Node {
    Kind kind;
    const char* term;
    int left;
    int right;
    PostingList list;
    double idf = 0;
};

class Query {
public:
    explicit Query(const char* text, bool stemming, bool ranked = false) : stemming(stemming) {
        if (std::strlen(text) > sizeof(strings) - max_parts) throw SearchError{"Query is too long"};
        split(text);
        if (ranked) {
            implicit_or = true;
            for (size_t i = 0; i < lexeme_count; ++i) {
                if (lexemes[i].kind != Kind::Term) implicit_or = false;
            }
        }
        root = parse_or();
        if (current() != Kind::End) throw SearchError{"Unexpected closing parenthesis"};
    }

    void connect(FILE* terms, FILE* term_offsets, uint64_t term_count, int format,
                 uint32_t document_count = 0) {
        for (size_t i = 0; i < node_count; ++i) {
            if (nodes[i].kind == Kind::Term) {
                nodes[i].list.format = format;
                find_term(terms, term_offsets, term_count, nodes[i].term, nodes[i].list);
                if (document_count && nodes[i].list.remaining) {
                    const double df = nodes[i].list.remaining;
                    nodes[i].idf = std::log(static_cast<double>(document_count) / df);
                }
            }
        }
    }

    void evaluate(FILE* postings, uint64_t start, uint64_t end, uint64_t* result,
                  double* scores = nullptr) {
        evaluate_node(root, postings, start, end, result, scores, true);
    }

private:
    void add_lexeme(Kind kind, const char* term = nullptr) {
        if (lexeme_count == max_parts) throw SearchError{"Query has too many parts"};
        lexemes[lexeme_count++] = {kind, term};
    }

    static void add_term(const char* term, void* context) {
        auto& query = *static_cast<Query*>(context);
        const size_t length = std::strlen(term) + 1;
        if (length > sizeof(query.strings) - query.used) throw SearchError{"Query is too long"};
        char* destination = query.strings + query.used;
        std::memcpy(destination, term, length);
        if (query.stemming) stem(destination);
        query.used += std::strlen(destination) + 1;
        query.add_lexeme(Kind::Term, destination);
    }

    void split(const char* text) {
        while (*text) {
            if (std::isspace(static_cast<unsigned char>(*text))) {
                ++text;
            } else if (*text == '&' || *text == '|') {
                if (text[1] != *text) throw SearchError{"Use && or ||"};
                add_lexeme(*text == '&' ? Kind::And : Kind::Or);
                text += 2;
            } else if (*text == '!' || *text == '(' || *text == ')') {
                add_lexeme(*text == '!' ? Kind::Not : *text == '(' ? Kind::Open : Kind::Close);
                ++text;
            } else {
                const char* start = text++;
                while (*text && !std::isspace(static_cast<unsigned char>(*text)) &&
                       !std::strchr("&|!()", *text)) {
                    ++text;
                }
                if (!visit_tokens(start, text - start, add_term, this)) {
                    throw SearchError{"Invalid UTF-8 in query"};
                }
            }
        }
        lexemes[lexeme_count] = {Kind::End, nullptr};
    }

    Kind current() const { return lexemes[position].kind; }

    int add_node(Kind kind, int left = -1, int right = -1, const char* term = nullptr) {
        if (node_count == max_parts) throw SearchError{"Query has too many operations"};
        nodes[node_count].kind = kind;
        nodes[node_count].term = term;
        nodes[node_count].left = left;
        nodes[node_count].right = right;
        return node_count++;
    }

    int parse_or() {
        int left = parse_and();
        while (current() == Kind::Or) {
            ++position;
            left = add_node(Kind::Or, left, parse_and());
        }
        return left;
    }

    int parse_and() {
        int left = parse_operand();
        while (current() == Kind::And || current() == Kind::Term ||
               current() == Kind::Not || current() == Kind::Open) {
            if (current() == Kind::And) ++position;
            left = add_node(implicit_or ? Kind::Or : Kind::And, left, parse_operand());
        }
        return left;
    }

    int parse_operand() {
        if (current() == Kind::Not) {
            ++position;
            return add_node(Kind::Not, parse_operand());
        }
        if (current() == Kind::Open) {
            ++position;
            const int node = parse_or();
            if (current() != Kind::Close) throw SearchError{"Missing closing parenthesis"};
            ++position;
            return node;
        }
        if (current() != Kind::Term) throw SearchError{"Expected a search term"};
        return add_node(Kind::Term, -1, -1, lexemes[position++].term);
    }

    void evaluate_node(int index, FILE* postings, uint64_t start, uint64_t end, uint64_t* result,
                       double* scores, bool positive) {
        Node& node = nodes[index];
        if (node.kind == Kind::Term) {
            std::memset(result, 0, words_per_block * sizeof(uint64_t));
            uint32_t id;
            while (node.list.peek(postings, id) && id < end) {
                if (id < start) throw SearchError{"Invalid posting"};
                const auto bit = id - start;
                result[bit / 64] |= uint64_t{1} << (bit % 64);
                if (scores && positive) {
                    scores[bit] += node.list.frequency * node.idf;
                }
                node.list.advance();
            }
            return;
        }
        evaluate_node(node.left, postings, start, end, result, scores,
                      node.kind == Kind::Not ? !positive : positive);
        if (node.kind == Kind::Not) {
            for (size_t i = 0; i < words_per_block; ++i) result[i] = ~result[i];
            return;
        }
        uint64_t right[words_per_block];
        evaluate_node(node.right, postings, start, end, right, scores, positive);
        for (size_t i = 0; i < words_per_block; ++i) {
            if (node.kind == Kind::And) result[i] &= right[i];
            else result[i] |= right[i];
        }
    }

    char strings[8192];
    Lexeme lexemes[max_parts + 1];
    Node nodes[max_parts];
    size_t used = 0;
    size_t lexeme_count = 0;
    size_t node_count = 0;
    size_t position = 0;
    int root;
    bool stemming;
    bool implicit_or = false;
};

bool better_hit(const RankedHit& a, const RankedHit& b) {
    if (a.score != b.score) return a.score > b.score;
    return a.document < b.document;
}

int compare_hits(const void* a, const void* b) {
    const auto& left = *static_cast<const RankedHit*>(a);
    const auto& right = *static_cast<const RankedHit*>(b);
    if (better_hit(left, right)) return -1;
    if (better_hit(right, left)) return 1;
    return 0;
}

void keep_hit(RankedHit* heap, size_t& size, size_t capacity, RankedHit hit) {
    if (size < capacity) {
        size_t slot = size++;
        while (slot && better_hit(heap[(slot - 1) / 2], hit)) {
            heap[slot] = heap[(slot - 1) / 2];
            slot = (slot - 1) / 2;
        }
        heap[slot] = hit;
        return;
    }
    if (!capacity || !better_hit(hit, heap[0])) return;

    size_t slot = 0;
    while (2 * slot + 1 < size) {
        size_t worse = 2 * slot + 1;
        const size_t sibling = worse + 1;
        if (sibling < size && better_hit(heap[worse], heap[sibling])) worse = sibling;
        if (!better_hit(hit, heap[worse])) break;
        heap[slot] = heap[worse];
        slot = worse;
    }
    heap[slot] = hit;
}

}

Article::~Article() {
    std::free(title);
    std::free(url);
}

SearchIndex::SearchIndex(const char* directory) {
    int version = 0;
    FILE* metadata = open_index_file(directory, "index.bin", nullptr, &version);
    try {
        document_count = read_number(metadata, 4);
        term_count = read_number(metadata, 8);
        stemming = version % 2 != 0;
        posting_format = version / 2 + 1;
        if (term_count > (INT64_MAX - 4) / 8) throw SearchError{"Invalid term count"};
        terms = open_index_file(directory, "terms.bin", "TRM1");
        term_offsets = open_index_file(directory, "term_offsets.bin", "TOF1");
        char signature[] = "PST1";
        signature[3] += posting_format - 1;
        postings = open_index_file(directory, "postings.bin", signature);
        documents = open_index_file(directory, "documents.bin", "DOC1");
        document_offsets = open_index_file(directory, "document_offsets.bin", "DOF1");
    } catch (...) {
        std::fclose(metadata);
        close_files();
        throw;
    }
    std::fclose(metadata);
}

SearchIndex::~SearchIndex() { close_files(); }

void SearchIndex::close_files() {
    FILE* files[] = {terms, term_offsets, postings, documents, document_offsets};
    for (FILE* file : files) {
        if (file) std::fclose(file);
    }
}

void SearchIndex::read_article(uint32_t id, Article& article) {
    if (id >= document_count) throw SearchError{"Invalid document id"};
    seek(documents, record_offset(document_offsets, id));
    std::free(article.title);
    article.title = nullptr;
    std::free(article.url);
    article.url = nullptr;
    article.title = read_string(documents);
    article.url = read_string(documents);
}

void SearchIndex::search(const char* text, bool (*match)(uint32_t, void*), void* context) {
    Query query(text, stemming);
    query.connect(terms, term_offsets, term_count, posting_format);
    for (uint64_t start = 0; start < document_count; start += documents_per_block) {
        const uint64_t next = start + documents_per_block;
        const uint64_t end = next < document_count ? next : document_count;
        uint64_t result[words_per_block];
        query.evaluate(postings, start, end, result);
        for (uint64_t bit = 0; bit < end - start; ++bit) {
            if ((result[bit / 64] & (uint64_t{1} << (bit % 64))) && !match(start + bit, context)) {
                return;
            }
        }
    }
}

size_t SearchIndex::rank(const char* text, RankedHit* hits, size_t capacity) {
    if (posting_format == 1) throw SearchError{"Ranked search needs an index with positions"};
    Query query(text, stemming, true);
    query.connect(terms, term_offsets, term_count, posting_format, document_count);
    size_t found = 0;
    size_t kept = 0;
    for (uint64_t start = 0; start < document_count; start += documents_per_block) {
        const uint64_t next = start + documents_per_block;
        const uint64_t end = next < document_count ? next : document_count;
        uint64_t result[words_per_block];
        double scores[documents_per_block]{};
        query.evaluate(postings, start, end, result, scores);
        for (uint64_t bit = 0; bit < end - start; ++bit) {
            if (!(result[bit / 64] & (uint64_t{1} << (bit % 64)))) continue;
            ++found;
            keep_hit(hits, kept, capacity, {static_cast<uint32_t>(start + bit), scores[bit]});
        }
    }
    if (kept) std::qsort(hits, kept, sizeof(*hits), compare_hits);
    return found;
}

void SearchIndex::measure_lists(ListStats (&groups)[3]) {
    if (posting_format == 1) throw SearchError{"The index does not contain positions"};
    for (uint64_t term = 0; term < term_count; ++term) {
        seek(terms, record_offset(term_offsets, term));
        const uint64_t text_length = read_number(terms, 4);
        if (fseeko(terms, text_length, SEEK_CUR) != 0) throw SearchError{"Invalid term length"};
        PostingList list;
        const uint64_t start = read_number(terms, 8);
        list.offset = start;
        list.remaining = read_number(terms, 4);
        list.format = posting_format;
        const uint32_t frequency = list.remaining;
        ListStats& group = groups[frequency <= 10 ? 0 : frequency <= 1000 ? 1 : 2];
        ++group.terms;
        group.documents += frequency;
        const auto begin = std::chrono::steady_clock::now();
        uint32_t id;
        while (list.peek(postings, id)) {
            group.positions += list.frequency;
            list.advance();
        }
        group.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
        group.bytes += list.offset - (list.length - list.position) - start;
    }
}
