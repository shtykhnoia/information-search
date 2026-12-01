#include "frequency_table.h"

#include <gtest/gtest.h>

namespace {

void expect_table(const FrequencyTable& table, const char* expected) {
    FILE* output = std::tmpfile();
    ASSERT_NE(output, nullptr);
    EXPECT_TRUE(table.print(output));
    std::rewind(output);
    char text[256]{};
    const size_t bytes = std::fread(text, 1, sizeof(text) - 1, output);
    EXPECT_LT(bytes, sizeof(text) - 1);
    std::fclose(output);
    EXPECT_STREQ(text, expected);
}

}

TEST(Zipf, PrintsCountsRanksAndPredictedFrequencies) {
    FrequencyTable table;
    for (const char* token : {"кино", "мир", "кино", "мир", "кино", "кино"}) {
        ASSERT_TRUE(table.add(token));
    }

    expect_table(table,
                 "rank\ttoken\tcount\tzipf\n"
                 "1\tкино\t4\t4\n"
                 "2\tмир\t2\t2\n");
}

TEST(Zipf, BreaksFrequencyTiesAlphabetically) {
    FrequencyTable table;
    ASSERT_TRUE(table.add("space"));
    ASSERT_TRUE(table.add("film"));

    expect_table(table,
                 "rank\ttoken\tcount\tzipf\n"
                 "1\tfilm\t1\t1\n"
                 "2\tspace\t1\t0.5\n");
}
