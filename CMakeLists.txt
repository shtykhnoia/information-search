cmake_minimum_required(VERSION 3.16)
project(mai_ir LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(common_headers INTERFACE)
target_include_directories(common_headers INTERFACE src/common)

add_library(tokenizer_core src/tokenizer/tokenizer.cpp)
target_include_directories(tokenizer_core PUBLIC src/tokenizer)

add_executable(tokenizer src/tokenizer/main.cpp)
target_link_libraries(tokenizer PRIVATE tokenizer_core)

add_library(stemmer_core src/stemmer/stemmer.cpp)
target_include_directories(stemmer_core PUBLIC src/stemmer)

if(UNIX)
    add_executable(stemmer src/stemmer/main.cpp)
    target_link_libraries(stemmer PRIVATE stemmer_core common_headers)

    add_library(zipf_core src/zipf/frequency_table.cpp)
    target_include_directories(zipf_core PUBLIC src/zipf)
    add_executable(zipf src/zipf/main.cpp)
    target_link_libraries(zipf PRIVATE zipf_core common_headers)

    add_library(index_core src/index/builder.cpp src/index/manifest.cpp)
    target_include_directories(index_core PUBLIC src/index)
    target_link_libraries(index_core PUBLIC common_headers PRIVATE stemmer_core)

    add_executable(index_builder src/index/main.cpp)
    target_link_libraries(index_builder PRIVATE index_core)

    add_library(search_core src/search/search.cpp src/search/html.cpp)
    target_include_directories(search_core PUBLIC src/search src/index)
    target_link_libraries(search_core PUBLIC common_headers PRIVATE tokenizer_core stemmer_core)

    add_executable(boolean_search src/search/main.cpp src/search/cli.cpp src/search/web.cpp)
    target_link_libraries(boolean_search PRIVATE search_core)

    add_executable(measure_postings src/search/measure.cpp)
    target_link_libraries(measure_postings PRIVATE search_core)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(GTest REQUIRED)
    include(GoogleTest)

    function(add_gtest_program name)
        add_executable(${name} ${ARGN})
        target_link_libraries(${name} PRIVATE GTest::gtest_main)
        gtest_discover_tests(${name})
    endfunction()

    add_gtest_program(stemmer_tests tests/stemmer/test_stemmer.cpp)
    target_link_libraries(stemmer_tests PRIVATE stemmer_core common_headers)

    add_gtest_program(tokenizer_tests tests/tokenizer/test_tokenizer.cpp)
    target_link_libraries(tokenizer_tests PRIVATE tokenizer_core)

    if(UNIX)
        add_gtest_program(zipf_tests tests/zipf/test_zipf.cpp)
        target_link_libraries(zipf_tests PRIVATE zipf_core common_headers)

        add_gtest_program(index_tests tests/index/test_index.cpp)
        target_link_libraries(index_tests PRIVATE index_core search_core)
    endif()
endif()
