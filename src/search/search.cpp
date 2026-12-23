#include "search.h"
#include "stemmer.h"
#include "token_visit.h"

#include <cctype>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits.h>

namespace {

constexpr std::size_t max_parts = 128;
constexpr std::size_t string_capacity = 8192;
constexpr std::uint32_t rare_documents = 10;
constexpr std::uint32_t medium_documents = 1000;

struct IndexView {
    const File& terms;
    const File& term_offsets;
    const File& postings;
    std::uint64_t term_count;
    std::uint32_t document_count;
    IndexVersion version;
};

File open_index_file(const char* directory, const char* name) {
    char path[PATH_MAX];
    const int length = std::snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (length < 0 || static_cast<std::size_t>(length) >= sizeof(path)) throw Error{"Index path is too long"};
    File file = File::open(path, "rb");
    if (!file) throw system_error("Cannot open index file", path);
    return file;
}

void check_signature(const File& file, const char* prefix, char digit) {
    if (read_signature(file.get(), prefix) != digit) throw Error{"Unsupported index format"};
}

std::size_t frequency_group(std::uint32_t documents) {
    if (documents <= rare_documents) return 0;
    return documents <= medium_documents ? 1 : 2;
}

class PostingList {
public:
    std::uint64_t next_byte = 0;
    std::uint32_t document = 0;
    std::uint32_t frequency = 0;
    PostingFormat format = PostingFormat::Documents;

    void start(std::uint64_t offset, std::uint32_t documents) {
        next_byte = offset;
        documents_left = documents;
    }

    std::uint32_t remaining() const {
        return documents_left;
    }

    bool contains(FILE* postings, std::uint32_t id) {
        skip_before(id);
        if (pending == 0) refill(postings);
        skip_before(id);
        if (pending == 0) return false;
        document = batch[head].document;
        frequency = batch[head].frequency;
        return document == id;
    }

    bool next(FILE* postings) {
        if (pending == 0) refill(postings);
        if (pending == 0) return false;
        document = batch[head].document;
        frequency = batch[head].frequency;
        ++head;
        --pending;
        return true;
    }

private:
    struct Entry {
        std::uint32_t document;
        std::uint32_t frequency;
    };

    static constexpr std::size_t batch_capacity = 256;

    void skip_before(std::uint32_t id) {
        while (pending > 0 && batch[head].document < id) {
            ++head;
            --pending;
        }
    }

    Entry read_entry(FILE* postings) {
        const std::uint32_t value = read_coordinate(postings, format);
        if (format == PostingFormat::Compressed) {
            if (value > UINT32_MAX - last_document) throw Error{"Invalid document gap"};
            last_document += value;
        } else {
            last_document = value;
        }
        std::uint32_t entry_frequency = 1;
        if (format != PostingFormat::Documents) {
            entry_frequency = 0;
            while (read_coordinate(postings, format) != 0) ++entry_frequency;
        }
        return {last_document, entry_frequency};
    }

    void refill(FILE* postings) {
        if (documents_left == 0) return;
        if (file_position(postings) != next_byte) file_seek(postings, next_byte);
        head = 0;
        pending = 0;
        do {
            batch[pending++] = read_entry(postings);
            --documents_left;
        } while (pending < batch_capacity && documents_left > 0);
        next_byte = file_position(postings);
    }

    Entry batch[batch_capacity];
    std::size_t head = 0;
    std::size_t pending = 0;
    std::uint32_t documents_left = 0;
    std::uint32_t last_document = 0;
};

void find_term(const File& terms, const File& term_offsets, std::uint64_t term_count, const char* token,
               PostingList& list) {
    std::uint64_t left = 0;
    std::uint64_t right = term_count;
    while (left < right) {
        const std::uint64_t middle = left + (right - left) / 2;
        term_offsets.seek(4 + middle * 8);
        terms.seek(read_number(term_offsets.get(), 8));
        char* candidate = read_string(terms.get());
        const int order = std::strcmp(token, candidate);
        std::free(candidate);
        if (order < 0) {
            right = middle;
        } else if (order > 0) {
            left = middle + 1;
        } else {
            const std::uint64_t offset = read_number(terms.get(), 8);
            const auto documents = static_cast<std::uint32_t>(read_number(terms.get(), 4));
            list.start(offset, documents);
            return;
        }
    }
}

enum class Kind { Term, And, Or, Not, Open, Close, End };

struct Lexeme {
    Kind kind;
    const char* term;
};

struct Node {
    Kind kind;
    const char* term = nullptr;
    Node* left = nullptr;
    Node* right = nullptr;
    PostingList list;
    bool scoring = true;
    double idf = 0;
};

class Query {
public:
    Query(const IndexView& index, const char* text, bool ranked) : stemming(index.version.stemming) {
        if (std::strlen(text) > sizeof(strings) - max_parts) throw Error{"Query is too long"};
        split(text);
        if (ranked && has_only_terms()) implicit_operator = Kind::Or;
        root = parse_or();
        if (current() != Kind::End) throw Error{"Unexpected closing parenthesis"};
        mark_scoring(root, true);
        connect(index);
    }

    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;

    bool matches(FILE* postings, std::uint32_t document, double& score) {
        return matches_node(*root, postings, document, score);
    }

private:
    void connect(const IndexView& index) {
        for (std::size_t i = 0; i < node_count; ++i) {
            Node& node = nodes[i];
            if (node.kind != Kind::Term) continue;
            node.list.format = index.version.format;
            find_term(index.terms, index.term_offsets, index.term_count, node.term, node.list);
            if (node.list.remaining() > 0) {
                node.idf = std::log(static_cast<double>(index.document_count) / node.list.remaining());
            }
        }
    }

    bool matches_node(Node& node, FILE* postings, std::uint32_t document, double& score) {
        switch (node.kind) {
        case Kind::Term:
            if (!node.list.contains(postings, document)) return false;
            if (node.scoring) score += node.list.frequency * node.idf;
            return true;
        case Kind::Not: {
            const bool matched = matches_node(*node.left, postings, document, score);
            return !matched;
        }
        case Kind::And: {
            const bool left = matches_node(*node.left, postings, document, score);
            const bool right = matches_node(*node.right, postings, document, score);
            return left && right;
        }
        default: {
            const bool left = matches_node(*node.left, postings, document, score);
            const bool right = matches_node(*node.right, postings, document, score);
            return left || right;
        }
        }
    }

    void split(const char* text) {
        while (*text) {
            if (std::isspace(static_cast<unsigned char>(*text))) {
                ++text;
            } else if (*text == '&' || *text == '|') {
                if (text[1] != *text) throw Error{"Use && or ||"};
                add_lexeme(*text == '&' ? Kind::And : Kind::Or);
                text += 2;
            } else if (*text == '!') {
                add_lexeme(Kind::Not);
                ++text;
            } else if (*text == '(') {
                add_lexeme(Kind::Open);
                ++text;
            } else if (*text == ')') {
                add_lexeme(Kind::Close);
                ++text;
            } else {
                const char* start = text;
                while (*text && !std::isspace(static_cast<unsigned char>(*text)) && !is_operator(*text)) ++text;
                if (!visit_tokens(start, static_cast<std::size_t>(text - start), add_term, this)) {
                    throw Error{"Invalid UTF-8 in query"};
                }
            }
        }
        lexemes[lexeme_count] = {Kind::End, nullptr};
    }

    static bool is_operator(char symbol) {
        return std::strchr("&|!()", symbol) != nullptr;
    }

    void add_lexeme(Kind kind, const char* term = nullptr) {
        if (lexeme_count == max_parts) throw Error{"Query has too many parts"};
        lexemes[lexeme_count++] = {kind, term};
    }

    void add_term(const char* term) {
        const std::size_t length = std::strlen(term) + 1;
        if (length > sizeof(strings) - used) throw Error{"Query is too long"};
        char* copy = strings + used;
        std::memcpy(copy, term, length);
        if (stemming) stem(copy);
        used += std::strlen(copy) + 1;
        add_lexeme(Kind::Term, copy);
    }

    static void add_term(const char* term, void* context) {
        static_cast<Query*>(context)->add_term(term);
    }

    bool has_only_terms() const {
        for (std::size_t i = 0; i < lexeme_count; ++i) {
            if (lexemes[i].kind != Kind::Term) return false;
        }
        return true;
    }

    Kind current() const {
        return lexemes[position].kind;
    }

    Node* add_node(Kind kind, Node* left = nullptr, Node* right = nullptr, const char* term = nullptr) {
        if (node_count == max_parts) throw Error{"Query has too many operations"};
        Node& node = nodes[node_count++];
        node.kind = kind;
        node.left = left;
        node.right = right;
        node.term = term;
        return &node;
    }

    Node* parse_or() {
        Node* left = parse_and();
        while (current() == Kind::Or) {
            ++position;
            left = add_node(Kind::Or, left, parse_and());
        }
        return left;
    }

    bool starts_operand() const {
        return current() == Kind::Term || current() == Kind::Not || current() == Kind::Open;
    }

    Node* parse_and() {
        Node* left = parse_operand();
        while (current() == Kind::And || starts_operand()) {
            if (current() == Kind::And) ++position;
            left = add_node(implicit_operator, left, parse_operand());
        }
        return left;
    }

    Node* parse_operand() {
        if (current() == Kind::Not) {
            ++position;
            return add_node(Kind::Not, parse_operand());
        }
        if (current() == Kind::Open) {
            ++position;
            Node* node = parse_or();
            if (current() != Kind::Close) throw Error{"Missing closing parenthesis"};
            ++position;
            return node;
        }
        if (current() != Kind::Term) throw Error{"Expected a search term"};
        return add_node(Kind::Term, nullptr, nullptr, lexemes[position++].term);
    }

    void mark_scoring(Node* node, bool positive) {
        if (node->kind == Kind::Term) {
            node->scoring = positive;
            return;
        }
        mark_scoring(node->left, node->kind == Kind::Not ? !positive : positive);
        if (node->right) mark_scoring(node->right, positive);
    }

    char strings[string_capacity];
    Lexeme lexemes[max_parts + 1];
    Node nodes[max_parts];
    std::size_t used = 0;
    std::size_t lexeme_count = 0;
    std::size_t node_count = 0;
    std::size_t position = 0;
    Node* root = nullptr;
    bool stemming;
    Kind implicit_operator = Kind::And;
};

class TopHits {
public:
    TopHits(RankedHit* hits, std::size_t capacity) : hits(hits), capacity(capacity) {
    }

    void offer(RankedHit hit) {
        std::size_t slot = count;
        while (slot > 0 && better(hit, hits[slot - 1])) --slot;
        if (slot == capacity) return;
        if (count < capacity) ++count;
        for (std::size_t i = count - 1; i > slot; --i) hits[i] = hits[i - 1];
        hits[slot] = hit;
    }

private:
    static bool better(const RankedHit& left, const RankedHit& right) {
        if (left.score != right.score) return left.score > right.score;
        return left.document < right.document;
    }

    RankedHit* hits;
    std::size_t capacity;
    std::size_t count = 0;
};

}

Article::~Article() {
    std::free(title);
    std::free(url);
}

void Article::set(char* new_title, char* new_url) {
    std::free(title);
    std::free(url);
    title = new_title;
    url = new_url;
}

SearchIndex::SearchIndex(const char* directory) {
    File metadata = open_index_file(directory, index_file);
    if (!parse_metadata_digit(read_signature(metadata.get(), "IDX"), version)) {
        throw Error{"Unsupported index format"};
    }
    document_count = static_cast<std::uint32_t>(read_number(metadata.get(), 4));
    term_count = read_number(metadata.get(), 8);
    if (term_count > static_cast<std::uint64_t>(INT64_MAX - 4) / 8) throw Error{"Invalid term count"};
    terms = open_index_file(directory, terms_file);
    check_signature(terms, "TRM", '1');
    term_offsets = open_index_file(directory, term_offsets_file);
    check_signature(term_offsets, "TOF", '1');
    postings = open_index_file(directory, postings_file);
    check_signature(postings, "PST", postings_digit(version.format));
    forward_index = open_index_file(directory, documents_file);
    check_signature(forward_index, "DOC", '1');
    forward_offsets = open_index_file(directory, document_offsets_file);
    check_signature(forward_offsets, "DOF", '1');
}

void SearchIndex::search(const char* text, bool (*match)(std::uint32_t, void*), void* context) const {
    Query query(IndexView{terms, term_offsets, postings, term_count, document_count, version}, text, false);
    for (std::uint32_t document = 0; document < document_count; ++document) {
        double score = 0;
        if (query.matches(postings.get(), document, score) && !match(document, context)) return;
    }
}

std::size_t SearchIndex::rank(const char* text, RankedHit* hits, std::size_t capacity) const {
    if (version.format == PostingFormat::Documents) {
        throw Error{"Ranked search needs an index with positions"};
    }
    Query query(IndexView{terms, term_offsets, postings, term_count, document_count, version}, text, true);
    TopHits top(hits, capacity);
    std::size_t found = 0;
    for (std::uint32_t document = 0; document < document_count; ++document) {
        double score = 0;
        if (!query.matches(postings.get(), document, score)) continue;
        ++found;
        top.offer({document, score});
    }
    return found;
}

void SearchIndex::read_article(std::uint32_t id, Article& article) const {
    if (id >= document_count) throw Error{"Invalid document id"};
    forward_offsets.seek(4 + static_cast<std::uint64_t>(id) * 8);
    forward_index.seek(read_number(forward_offsets.get(), 8));
    char* title = read_string(forward_index.get());
    char* url = read_string(forward_index.get());
    article.set(title, url);
}

void SearchIndex::measure_lists(ListStats (&groups)[3]) const {
    if (version.format == PostingFormat::Documents) throw Error{"The index does not contain positions"};
    for (std::uint64_t index = 0; index < term_count; ++index) {
        term_offsets.seek(4 + index * 8);
        terms.seek(read_number(term_offsets.get(), 8));
        terms.skip(read_number(terms.get(), 4));
        PostingList list;
        const std::uint64_t list_offset = read_number(terms.get(), 8);
        const std::uint32_t documents = static_cast<std::uint32_t>(read_number(terms.get(), 4));
        list.format = version.format;
        list.start(list_offset, documents);
        ListStats& group = groups[frequency_group(documents)];
        ++group.terms;
        group.documents += documents;
        const auto start = std::chrono::steady_clock::now();
        while (list.next(postings.get())) group.positions += list.frequency;
        group.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        group.bytes += list.next_byte - list_offset;
    }
}
