#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include "ir/inverted_index.hpp"
#include "ir/query_parser.hpp"

namespace {

using Clock = std::chrono::steady_clock;

enum class SearchMode {
    Auto,
    Boolean,
    Bm25,
};

struct CliOptions {
    std::filesystem::path corpus_dir = "data/abstracts";
    std::filesystem::path stopwords_path = "data/stopwords.txt";
    std::filesystem::path save_index_path;
    std::filesystem::path load_index_path;
    std::string single_query;
    SearchMode mode = SearchMode::Auto;
    size_t top_k = 10;
    bool explain = false;
    bool benchmark = false;
};

void print_usage() {
    std::cout
        << "Usage: brm [options]\n"
        << "  --corpus <dir>       Corpus directory of .txt files (default: data/abstracts)\n"
        << "  --stopwords <file>   Stopword list file (default: data/stopwords.txt)\n"
        << "  --query <expr>       Run a single query and exit\n"
        << "  --mode <mode>        auto | boolean | bm25 (default: auto)\n"
        << "  --top <k>            Max results to display (default: 10)\n"
        << "  --save-index <file>  Serialize built index to a binary file\n"
        << "  --load-index <file>  Load prebuilt binary index instead of parsing corpus\n"
        << "  --explain            Print parsed AST and query mode\n"
        << "  --benchmark          Run built-in latency benchmark on the loaded corpus\n"
        << "  -h, --help           Show this help\n";
}

void run_query(
    const std::string& raw_query,
    const ir::InvertedIndex& index,
    SearchMode mode,
    size_t top_k,
    bool explain) {
    auto t0 = Clock::now();
    ir::QueryPlan plan;
    try {
        plan = ir::parse_query(raw_query, index.tokenizer());
    } catch (const std::exception& ex) {
        std::cerr << "Parse error: " << ex.what() << "\n";
        return;
    }

    if (!plan.root) return;

    bool use_boolean =
        (mode == SearchMode::Boolean) || (mode == SearchMode::Auto && plan.has_boolean_ops);

    std::vector<ir::SearchHit> hits;
    size_t total_matches = 0;

    if (use_boolean) {
        auto matched_ids = ir::evaluate_boolean(*plan.root, index);
        total_matches = matched_ids.size();
        hits = index.rank_bm25(plan.highlight_terms, &matched_ids, top_k);
    } else {
        auto all_hits = index.rank_bm25(plan.highlight_terms, nullptr, 0);
        total_matches = all_hits.size();
        if (top_k > 0 && all_hits.size() > top_k) all_hits.resize(top_k);
        hits = std::move(all_hits);
    }

    auto elapsed_us =
        std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();

    if (explain) {
        std::cout << "  AST  : " << plan.root->to_string() << "\n";
        std::cout << "  Mode : " << (use_boolean ? "Boolean filter + BM25 rank" : "Ranked BM25")
                  << "\n";
    }

    std::cout << "Found " << total_matches << " match" << (total_matches == 1 ? "" : "es")
              << " in " << std::fixed << std::setprecision(2) << (static_cast<double>(elapsed_us) / 1000.0)
              << " ms (" << elapsed_us << " us)\n";

    if (hits.empty()) {
        std::cout << "  (no matching documents)\n";
        return;
    }

    for (size_t i = 0; i < hits.size(); ++i) {
        const auto& h = hits[i];
        const auto* doc = index.get_document(h.doc_id);
        std::cout << "  " << std::setw(2) << (i + 1) << ". [doc " << std::setw(3) << h.doc_id << "] "
                  << std::left << std::setw(10) << (doc ? doc->name : "") << std::right
                  << "  BM25=" << std::fixed << std::setprecision(3) << h.score << "\n";
        if (!h.snippet.empty()) {
            std::cout << "      " << h.snippet << "\n";
        }
    }
}

void run_benchmark(const ir::InvertedIndex& index) {
    struct BenchCase {
        const char* label;
        const char* query;
        SearchMode mode;
    };
    const std::vector<BenchCase> cases = {
        {"Single term", "algorithm", SearchMode::Boolean},
        {"Boolean AND", "neural AND network", SearchMode::Boolean},
        {"Complex nested", "(neural OR genetic) AND network AND NOT hardware", SearchMode::Boolean},
        {"Quoted phrase", "\"neural network\"", SearchMode::Boolean},
        {"Proximity /3", "data /3 mining", SearchMode::Boolean},
        {"Ranked BM25", "machine learning classification feature selection", SearchMode::Bm25},
    };

    constexpr int kIterations = 200;
    std::cout << "\nBenchmark (" << kIterations << " runs per query, O2 optimized):\n";
    std::cout << "  " << std::left << std::setw(18) << "Category" << std::setw(50) << "Query"
              << std::right << std::setw(8) << "Hits" << std::setw(12) << "Avg (us)" << "\n";
    std::cout << "  " << std::string(88, '-') << "\n";

    for (const auto& c : cases) {
        size_t hit_count = 0;
        auto t0 = Clock::now();
        for (int i = 0; i < kIterations; ++i) {
            auto plan = ir::parse_query(c.query, index.tokenizer());
            if (c.mode == SearchMode::Boolean) {
                auto ids = ir::evaluate_boolean(*plan.root, index);
                hit_count = ids.size();
            } else {
                auto ranked = index.rank_bm25(plan.highlight_terms, nullptr, 10);
                hit_count = ranked.size();
            }
        }
        auto total_us =
            std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count();
        double avg_us = static_cast<double>(total_us) / kIterations;

        std::cout << "  " << std::left << std::setw(18) << c.label << std::setw(50) << c.query
                  << std::right << std::setw(8) << hit_count << std::setw(11) << std::fixed
                  << std::setprecision(1) << avg_us << "\n";
    }
}

}  // namespace

int main(int argc, char** argv) {
    CliOptions opts;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "-h" || arg == "--help") {
            print_usage();
            return 0;
        } else if (arg == "--corpus" && i + 1 < argc) {
            opts.corpus_dir = argv[++i];
        } else if (arg == "--stopwords" && i + 1 < argc) {
            opts.stopwords_path = argv[++i];
        } else if (arg == "--query" && i + 1 < argc) {
            opts.single_query = argv[++i];
        } else if (arg == "--mode" && i + 1 < argc) {
            std::string m = argv[++i];
            if (m == "boolean") opts.mode = SearchMode::Boolean;
            else if (m == "bm25") opts.mode = SearchMode::Bm25;
            else opts.mode = SearchMode::Auto;
        } else if (arg == "--top" && i + 1 < argc) {
            opts.top_k = static_cast<size_t>(std::stoul(argv[++i]));
        } else if (arg == "--save-index" && i + 1 < argc) {
            opts.save_index_path = argv[++i];
        } else if (arg == "--load-index" && i + 1 < argc) {
            opts.load_index_path = argv[++i];
        } else if (arg == "--explain") {
            opts.explain = true;
        } else if (arg == "--benchmark") {
            opts.benchmark = true;
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            print_usage();
            return 1;
        }
    }

    ir::Tokenizer tokenizer;
    if (std::filesystem::exists(opts.stopwords_path)) {
        tokenizer.load_stopwords(opts.stopwords_path);
    }

    ir::InvertedIndex index(std::move(tokenizer));
    auto t_load0 = Clock::now();
    if (!opts.load_index_path.empty()) {
        if (!index.load_binary(opts.load_index_path)) {
            std::cerr << "Failed to load binary index from " << opts.load_index_path << "\n";
            return 1;
        }
    } else {
        size_t count = index.build_from_directory(opts.corpus_dir);
        if (count == 0) {
            std::cerr << "No .txt documents found in " << opts.corpus_dir << "\n";
            return 1;
        }
    }
    auto load_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_load0).count();

    if (!opts.save_index_path.empty()) {
        auto t_save0 = Clock::now();
        if (!index.save_binary(opts.save_index_path)) {
            std::cerr << "Failed to save binary index to " << opts.save_index_path << "\n";
            return 1;
        }
        auto save_ms =
            std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_save0).count();
        std::cout << "Saved binary index to " << opts.save_index_path << " (" << save_ms
                  << " ms)\n";
    }

    auto st = index.stats();
    std::cout << "Indexed " << st.document_count << " docs | " << st.vocab_size << " unique stems | "
              << st.total_postings << " postings | avg len " << std::fixed << std::setprecision(1)
              << st.avg_doc_length << " tokens (" << load_ms << " ms)\n";

    if (opts.benchmark) {
        run_benchmark(index);
        return 0;
    }

    if (!opts.single_query.empty()) {
        run_query(opts.single_query, index, opts.mode, opts.top_k, opts.explain);
        return 0;
    }

    std::cout << "\nInteractive Search REPL. Examples:\n"
              << "  (neural OR deep) AND network AND NOT hardware\n"
              << "  \"information retrieval\"    |   data /3 mining   |   machine learning\n"
              << "Commands: :mode auto|boolean|bm25, :explain, :quit\n\n";

    std::string line;
    while (true) {
        std::cout << "brm> " << std::flush;
        if (!std::getline(std::cin, line)) break;
        if (line.empty()) continue;
        if (line == ":quit" || line == ":q" || line == "exit") break;
        if (line == ":explain") {
            opts.explain = !opts.explain;
            std::cout << "Explain mode: " << (opts.explain ? "ON" : "OFF") << "\n";
            continue;
        }
        if (line == ":mode auto") {
            opts.mode = SearchMode::Auto;
            std::cout << "Mode: auto\n";
            continue;
        }
        if (line == ":mode boolean") {
            opts.mode = SearchMode::Boolean;
            std::cout << "Mode: boolean\n";
            continue;
        }
        if (line == ":mode bm25") {
            opts.mode = SearchMode::Bm25;
            std::cout << "Mode: bm25\n";
            continue;
        }
        run_query(line, index, opts.mode, opts.top_k, opts.explain);
        std::cout << "\n";
    }

    return 0;
}
