#include "tokenizer.h"
#include <gtest/gtest.h>

TEST(Tokenizer, Lowercase) {
    const std::vector<std::string> expected{"ёжик", "в", "тумане", "the", "matrix"};
    EXPECT_EQ(tokenize("Ёжик в тумане / The Matrix"), expected);
}

TEST(Tokenizer, TitleWithPunctuation) {
    const std::vector<std::string> expected{"человек", "паук", "через", "вселенные", "3d"};
    EXPECT_EQ(tokenize("«Человек-паук: Через вселенные» (3D)"), expected);
}

TEST(Tokenizer, RepeatedWords) {
    const std::vector<std::string> expected{"кино", "о", "кино"};
    EXPECT_EQ(tokenize("Кино о кино"), expected);
}

TEST(Tokenizer, EmptyText) {
    EXPECT_TRUE(tokenize("").empty());
    EXPECT_TRUE(tokenize(" \n").empty());
}

TEST(Tokenizer, SeparatesWordsAcrossLines) {
    const std::vector<std::string> expected{"назад", "в", "будущее"};
    EXPECT_EQ(tokenize("Назад\r\nв\tбудущее"), expected);
}

TEST(Tokenizer, TitleWithYear) {
    const std::vector<std::string> expected{"матрица", "1999"};
    EXPECT_EQ(tokenize("Матрица (1999)"), expected);
}
