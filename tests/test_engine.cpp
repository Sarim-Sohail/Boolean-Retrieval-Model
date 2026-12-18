#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "ir/inverted_index.hpp"
#include "ir/porter_stemmer.hpp"
#include "ir/query_parser.hpp"

namespace {

int g_passed = 0;

#define CHECK(cond, msg)                                                                        \
    do {                                                                                        \
        if (!(cond)) {                                                                          \
            std::cerr << "[FAIL] " << __func__ << ":" << __LINE__ << " -> " << (msg) << "\n";   \
            return false;                                                                       \
        }                                                                                       \
    } while (0)

bool test_porter_stemmer() {
    CHECK(ir::porter_stem("caresses") == "caress", "caresses -> caress");
    CHECK(ir::porter_stem("ponies") == "poni", "ponies -> poni");
    CHECK(ir::porter_stem("running") == "run", "running -> run");
    CHECK(ir::porter_stem("relational") == "relat", "relational -> relat");
    CHECK(ir::porter_stem("retrievals") == "retriev", "retrievals -> retriev");
    CHECK(ir::porter_stem("networks") == "network", "networks -> network");
    CHECK(ir::porter_stem("classification") == "classif", "classification -> classif");
    return true;
}

bool test_boolean_and_precedence() {
    ir::Tokenizer tok;
    tok.add_stopword("the");
    tok.add_stopword("and");

    ir::InvertedIndex idx(tok);
    idx.add_document(1, "1.txt", "neural network architecture for image recognition");
    idx.add_document(2, "2.txt", "deep learning models on gpu hardware");
    idx.add_document(3, "3.txt", "neural network running on custom hardware");
    idx.add_document(4, "4.txt", "information retrieval with boolean queries");
    idx.finalize();

    // Parentheses + precedence: (neural OR deep) AND NOT hardware -> doc 1 only
    auto plan1 = ir::parse_query("(neural OR deep) AND NOT hardware", idx.tokenizer());
    auto res1 = ir::evaluate_boolean(*plan1.root, idx);
    CHECK((res1 == std::vector<uint32_t>{1}), "expected {1} for (neural OR deep) AND NOT hardware");

    // De Morgan equivalence: NOT (neural OR hardware) == (NOT neural) AND (NOT hardware)
    auto dm_a = ir::parse_query("NOT (neural OR hardware)", idx.tokenizer());
    auto dm_b = ir::parse_query("(NOT neural) AND (NOT hardware)", idx.tokenizer());
    auto ra = ir::evaluate_boolean(*dm_a.root, idx);
    auto rb = ir::evaluate_boolean(*dm_b.root, idx);
    CHECK(ra == rb && (ra == std::vector<uint32_t>{4}), "De Morgan law must hold");

    // Case-insensitive operators & stemming ("networks" -> "network", "architectures" -> "architectur")
    auto plan2 = ir::parse_query("networks and architectures", idx.tokenizer());
    auto res2 = ir::evaluate_boolean(*plan2.root, idx);
    CHECK((res2 == std::vector<uint32_t>{1}), "stemmed AND match expected {1}");
    return true;
}

bool test_phrase_and_proximity() {
    ir::Tokenizer tok;
    ir::InvertedIndex idx(tok);
    idx.add_document(1, "1.txt", "information retrieval systems use inverted indexes");
    idx.add_document(2, "2.txt", "retrieval of information is fast with indexes");
    idx.add_document(3, "3.txt", "information processing and fast data retrieval systems");
    idx.finalize();

    // Exact phrase: only doc 1 has adjacent "information retrieval"
    auto phrase = ir::parse_query("\"information retrieval\"", idx.tokenizer());
    auto pres = ir::evaluate_boolean(*phrase.root, idx);
    CHECK((pres == std::vector<uint32_t>{1}), "exact phrase should match only doc 1");

    // Proximity /1 (up to 1 intervening word): doc 1 (0 gap) and doc 2 (1 gap: "of")
    auto prox_inline = ir::parse_query("information /1 retrieval", idx.tokenizer());
    auto prox_legacy = ir::parse_query("information retrieval /1", idx.tokenizer());
    auto r_in = ir::evaluate_boolean(*prox_inline.root, idx);
    auto r_leg = ir::evaluate_boolean(*prox_legacy.root, idx);
    CHECK((r_in == std::vector<uint32_t>{1, 2}), "proximity /1 should match docs 1 and 2");
    CHECK(r_in == r_leg, "inline and legacy proximity syntax must agree");

    // Proximity /4 also includes doc 3 (4 intervening words)
    auto prox4 = ir::parse_query("information /4 retrieval", idx.tokenizer());
    auto r4 = ir::evaluate_boolean(*prox4.root, idx);
    CHECK((r4 == std::vector<uint32_t>{1, 2, 3}), "proximity /4 should match all 3 docs");
    return true;
}

bool test_bm25_ranking_and_binary_roundtrip() {
    ir::Tokenizer tok;
    ir::InvertedIndex idx(tok);
    idx.add_document(1, "1.txt", "graph shortest path algorithm");
    idx.add_document(2, "2.txt", "graph graph graph algorithm shortest path traversal");
    idx.add_document(3, "3.txt", "database indexing trees");
    idx.finalize();

    auto plan = ir::parse_query("graph", idx.tokenizer());
    auto hits = idx.rank_bm25(plan.highlight_terms, nullptr, 5);
    CHECK(hits.size() == 2, "expected 2 BM25 hits for 'graph'");
    CHECK(hits[0].doc_id == 2, "doc 2 has higher term frequency and should rank first");
    CHECK(hits[0].score > hits[1].score, "top hit BM25 score must exceed second hit");

    // Binary save + load round-trip
    auto tmp_path = std::filesystem::temp_directory_path() / "brm_test_index.bin";
    CHECK(idx.save_binary(tmp_path), "save_binary must succeed");

    ir::InvertedIndex loaded(tok);
    CHECK(loaded.load_binary(tmp_path), "load_binary must succeed");
    std::filesystem::remove(tmp_path);

    auto s1 = idx.stats();
    auto s2 = loaded.stats();
    CHECK(s1.document_count == s2.document_count, "doc count preserved");
    CHECK(s1.vocab_size == s2.vocab_size, "vocab size preserved");
    CHECK(s1.total_postings == s2.total_postings, "postings count preserved");

    auto loaded_hits = loaded.rank_bm25(plan.highlight_terms, nullptr, 5);
    CHECK(loaded_hits.size() == hits.size(), "loaded hit count matches");
    CHECK(std::fabs(loaded_hits[0].score - hits[0].score) < 1e-9, "loaded BM25 score matches");
    return true;
}

bool test_real_abstracts_corpus(const std::filesystem::path& data_dir) {
    auto abstracts_dir = data_dir / "abstracts";
    auto stopwords_file = data_dir / "stopwords.txt";
    if (!std::filesystem::exists(abstracts_dir)) {
        std::cout << "  (skipped corpus test: " << abstracts_dir << " not found)\n";
        return true;
    }

    ir::Tokenizer tok;
    CHECK(tok.load_stopwords(stopwords_file), "stopwords file should load");
    CHECK(tok.stopword_count() >= 20, "expected >= 20 stopwords");

    ir::InvertedIndex idx(tok);
    size_t count = idx.build_from_directory(abstracts_dir);
    CHECK(count == 448, "expected all 448 abstracts indexed");

    auto plan = ir::parse_query("(neural OR genetic) AND algorithm", idx.tokenizer());
    auto matches = ir::evaluate_boolean(*plan.root, idx);
    CHECK(!matches.empty(), "compound Boolean query should match real abstracts");

    auto ranked = idx.rank_bm25(plan.highlight_terms, &matches, 5);
    CHECK(!ranked.empty() && ranked[0].score > 0.0, "BM25 ranking on real abstracts works");
    CHECK(!ranked[0].snippet.empty(), "snippet extraction should be non-empty");
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    std::filesystem::path data_dir = argc > 1 ? std::filesystem::path(argv[1]) : std::filesystem::path("data");

    const std::vector<std::pair<std::string, bool (*)()>> unit_tests = {
        {"porter_stemmer", test_porter_stemmer},
        {"boolean_and_precedence", test_boolean_and_precedence},
        {"phrase_and_proximity", test_phrase_and_proximity},
        {"bm25_and_binary_roundtrip", test_bm25_ranking_and_binary_roundtrip},
    };

    for (const auto& [name, fn] : unit_tests) {
        if (!fn()) return 1;
        ++g_passed;
        std::cout << "[PASS] " << name << "\n";
    }

    if (!test_real_abstracts_corpus(data_dir)) return 1;
    ++g_passed;
    std::cout << "[PASS] real_abstracts_corpus (448 docs)\n";

    std::cout << "\nAll " << g_passed << " test suites passed.\n";
    return 0;
}
