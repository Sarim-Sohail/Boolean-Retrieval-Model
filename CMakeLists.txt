cmake_minimum_required(VERSION 3.16)
project(boolean_retrieval_model VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(ir_core STATIC
    src/porter_stemmer.cpp
    src/tokenizer.cpp
    src/inverted_index.cpp
    src/query_parser.cpp
)
target_include_directories(ir_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(MSVC)
    target_compile_options(ir_core PRIVATE /W4 /utf-8)
else()
    target_compile_options(ir_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(brm src/main.cpp)
target_link_libraries(brm PRIVATE ir_core)

enable_testing()
add_executable(brm_tests tests/test_engine.cpp)
target_link_libraries(brm_tests PRIVATE ir_core)
add_test(NAME brm_unit_tests COMMAND brm_tests ${CMAKE_CURRENT_SOURCE_DIR}/data)
