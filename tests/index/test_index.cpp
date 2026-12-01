#include "builder.h"
#include "search.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <initializer_list>
#include <unistd.h>

namespace {

constexpr size_t small_sort_buffer = 128;
constexpr uint32_t matrix = 0;
constexpr uint32_t space = 1;

class IndexTest : public testing::Test {
protected:
    char root[64] = "/tmp/mai-index-XXXXXX";
    char output[128]{};

    void SetUp() override {
        ASSERT_NE(mkdtemp(root), nullptr);
        std::snprintf(output, sizeof(output), "%s/index", root);
        write_file("manifest.jsonl",
                   "{\"file\":\"one.txt\",\"title\":\"The \\\"Matrix\\\"\",\"url\":\"https://example.test/matrix\"}\n"
                   "{\"file\":\"two.txt\",\"title\":\"Space\",\"url\":\"https://example.test/space\"}\n");
        write_file("one.txt", "matrix\nneo\nmatrix\nmatrix\nmatrix\nmatrix\n");
        write_file("two.txt", "space\nmatrix\n");
    }

    void TearDown() override {
        if (!output[0]) return;
        char path[192];
        for (const char* name : {"documents.bin", "document_offsets.bin", "terms.bin",
                                 "term_offsets.bin", "postings.bin", "index.bin"}) {
            std::snprintf(path, sizeof(path), "%s/%s", output, name);
            unlink(path);
        }
        rmdir(output);
        for (const char* name : {"manifest.jsonl", "one.txt", "two.txt"}) {
            std::snprintf(path, sizeof(path), "%s/%s", root, name);
            unlink(path);
        }
        rmdir(root);
    }

    void write_file(const char* name, const char* text) {
        char path[192];
        std::snprintf(path, sizeof(path), "%s/%s", root, name);
        FILE* file = std::fopen(path, "wb");
        ASSERT_NE(file, nullptr);
        EXPECT_GE(std::fputs(text, file), 0);
        EXPECT_EQ(std::fclose(file), 0);
    }

    FILE* open_index(const char* name) {
        char path[192];
        std::snprintf(path, sizeof(path), "%s/%s", output, name);
        return std::fopen(path, "rb");
    }
};

struct Matches {
    uint32_t ids[2]{};
    size_t count = 0;
};

bool save_match(uint32_t id, void* context) {
    auto& matches = *static_cast<Matches*>(context);
    if (matches.count == 2) {
        ADD_FAILURE() << "Unexpected document " << id;
        return false;
    }
    matches.ids[matches.count++] = id;
    return true;
}

void expect_matches(SearchIndex& index, const char* query,
                    std::initializer_list<uint32_t> expected) {
    SCOPED_TRACE(query);
    Matches matches;
    index.search(query, save_match, &matches);
    ASSERT_EQ(matches.count, expected.size());
    size_t i = 0;
    for (uint32_t id : expected) {
        EXPECT_EQ(matches.ids[i], id);
        ++i;
    }
}

TEST_F(IndexTest, MergesRepeatsAcrossRuns) {
    build_index(root, output, small_sort_buffer);
    FILE* postings = open_index("postings.bin");
    ASSERT_NE(postings, nullptr);
    ASSERT_EQ(std::fseek(postings, 0, SEEK_END), 0);
    const long postings_bytes = std::ftell(postings);
    std::fclose(postings);

    constexpr long header_bytes = 4;
    constexpr long distinct_term_document_pairs = 4;
    EXPECT_EQ(postings_bytes, header_bytes + distinct_term_document_pairs * 4);
    SearchIndex index(output);
    expect_matches(index, "matrix", {matrix, space});
    expect_matches(index, "neo", {matrix});
    expect_matches(index, "space", {space});
}

TEST_F(IndexTest, ReadsTitleAndUrlById) {
    build_index(root, output, small_sort_buffer);
    SearchIndex index(output);
    Article article;
    index.read_article(space, article);
    EXPECT_STREQ(article.title, "Space");
    EXPECT_STREQ(article.url, "https://example.test/space");

    index.read_article(matrix, article);
    EXPECT_STREQ(article.title, "The \"Matrix\"");
    EXPECT_STREQ(article.url, "https://example.test/matrix");
}

TEST_F(IndexTest, SearchesWithAndOrNot) {
    build_index(root, output, small_sort_buffer);
    SearchIndex index(output);
    expect_matches(index, "matrix && neo", {matrix});
    expect_matches(index, "  MATRIX   !neo  ", {space});
    expect_matches(index, "neo || space", {matrix, space});
}

TEST_F(IndexTest, ParenthesesChangeTheResult) {
    build_index(root, output, small_sort_buffer);
    SearchIndex index(output);
    expect_matches(index, "matrix || neo && space", {matrix, space});
    expect_matches(index, "(matrix || neo) && space", {space});
}

TEST_F(IndexTest, UnknownWordHasNoMatches) {
    build_index(root, output, small_sort_buffer);
    SearchIndex index(output);
    expect_matches(index, "matrix && interstellar", {});
    expect_matches(index, "neo || interstellar", {matrix});
    expect_matches(index, "!interstellar", {matrix, space});
}

TEST_F(IndexTest, RejectsIncompleteExpressions) {
    build_index(root, output, small_sort_buffer);
    SearchIndex index(output);
    Matches matches;
    EXPECT_THROW(index.search("(matrix || space", save_match, &matches), SearchError);
    EXPECT_THROW(index.search("matrix &&", save_match, &matches), SearchError);
}

TEST_F(IndexTest, SearchesDifferentFormsOfTheSameWord) {
    write_file("one.txt", "математика\nучителя\n");
    write_file("two.txt", "математика\nшкола\n");
    build_index(root, output, small_sort_buffer, true);
    SearchIndex index(output);
    expect_matches(index, "учителю && математика", {0});
    expect_matches(index, "учитель && математика", {0});
}

TEST_F(IndexTest, CompressedIndexKeepsEveryPosition) {
    build_index(root, output, small_sort_buffer, false, PostingFormat::Compressed);
    SearchIndex index(output);
    ListStats groups[3];
    index.measure_lists(groups);
    EXPECT_EQ(groups[0].terms, 3);
    EXPECT_EQ(groups[0].documents, 4);
    EXPECT_EQ(groups[0].positions, 8);
    EXPECT_EQ(groups[0].bytes, 16);

    expect_matches(index, "matrix !neo", {space});
}

TEST_F(IndexTest, FixedWidthPositionsGiveSameMatches) {
    build_index(root, output, small_sort_buffer, false, PostingFormat::Positions);
    SearchIndex index(output);
    ListStats groups[3];
    index.measure_lists(groups);
    EXPECT_EQ(groups[0].positions, 8);
    EXPECT_EQ(groups[0].bytes, 64);

    expect_matches(index, "matrix !neo", {space});
}

TEST_F(IndexTest, EncodesPositionAfter127Tokens) {
    char path[192];
    std::snprintf(path, sizeof(path), "%s/one.txt", root);
    FILE* tokens = std::fopen(path, "w");
    ASSERT_NE(tokens, nullptr);
    for (int i = 0; i < 130; ++i) std::fputs("neo\n", tokens);
    std::fputs("matrix\n", tokens);
    ASSERT_EQ(std::fclose(tokens), 0);
    write_file("two.txt", "space\n");
    build_index(root, output, small_sort_buffer, false, PostingFormat::Compressed);

    FILE* postings = open_index("postings.bin");
    ASSERT_NE(postings, nullptr);
    std::fseek(postings, 4, SEEK_SET);
    const int document_gap = std::fgetc(postings);
    const int position_low_bits = std::fgetc(postings);
    const int position_high_bits = std::fgetc(postings);
    const int end_of_positions = std::fgetc(postings);
    std::fclose(postings);

    EXPECT_EQ(document_gap, 0);
    EXPECT_EQ(position_low_bits, 0x80 | (131 % 128));
    EXPECT_EQ(position_high_bits, 131 / 128);
    EXPECT_EQ(end_of_positions, 0);
}

TEST_F(IndexTest, RanksMoreFrequentTermsFirst) {
    write_file("one.txt", "matrix\nneo\n");
    write_file("two.txt", "matrix\nspace\nspace\n");
    build_index(root, output, small_sort_buffer, false, PostingFormat::Compressed);
    SearchIndex index(output);
    RankedHit hits[2];

    ASSERT_EQ(index.rank("neo space", hits, 2), 2);
    EXPECT_EQ(hits[0].document, 1);
    EXPECT_EQ(hits[1].document, 0);
    EXPECT_NEAR(hits[0].score, 2 * hits[1].score, 0.000001);
}

TEST_F(IndexTest, TopOneKeepsBestOfAllMatches) {
    write_file("one.txt", "neo\n");
    write_file("two.txt", "space\nspace\n");
    build_index(root, output, small_sort_buffer, false, PostingFormat::Compressed);
    SearchIndex index(output);
    RankedHit hits[1];
    ASSERT_EQ(index.rank("neo space", hits, 1), 2);
    EXPECT_EQ(hits[0].document, 1);
}

TEST_F(IndexTest, CommonWordScoresZeroAndRareWordScoresLogTwo) {
    build_index(root, output, small_sort_buffer, false, PostingFormat::Positions);
    SearchIndex index(output);
    RankedHit hits[2];
    ASSERT_EQ(index.rank("matrix neo", hits, 2), 2);
    EXPECT_EQ(hits[0].document, matrix);
    EXPECT_DOUBLE_EQ(hits[0].score, std::log(2.0));
    EXPECT_EQ(hits[1].document, space);
    EXPECT_DOUBLE_EQ(hits[1].score, 0.0);
}

TEST_F(IndexTest, RankedQueryStillHonorsBooleanOperators) {
    build_index(root, output, small_sort_buffer, false, PostingFormat::Positions);
    SearchIndex index(output);
    RankedHit hits[2];
    EXPECT_EQ(index.rank("neo && space", hits, 2), 0);
    ASSERT_EQ(index.rank("matrix && !neo", hits, 2), 1);
    EXPECT_EQ(hits[0].document, 1);
}

}
