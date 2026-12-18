#include "ir/inverted_index.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace ir {
namespace {

constexpr char kMagic[8] = {'B', 'R', 'M', 'I', 'D', 'X', '0', '2'};

template <typename T>
void write_pod(std::ostream& os, const T& value) {
    os.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <typename T>
bool read_pod(std::istream& is, T& value) {
    return static_cast<bool>(is.read(reinterpret_cast<char*>(&value), sizeof(T)));
}

void write_str(std::ostream& os, const std::string& s) {
    uint32_t len = static_cast<uint32_t>(s.size());
    write_pod(os, len);
    if (len > 0) os.write(s.data(), len);
}

bool read_str(std::istream& is, std::string& s) {
    uint32_t len = 0;
    if (!read_pod(is, len)) return false;
    s.resize(len);
    if (len > 0 && !is.read(s.data(), len)) return false;
    return true;
}

bool try_parse_uint(const std::string& s, uint32_t& out) {
    if (s.empty()) return false;
    uint64_t val = 0;
    for (char c : s) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + static_cast<uint64_t>(c - '0');
        if (val > 0xFFFFFFFFULL) return false;
    }
    out = static_cast<uint32_t>(val);
    return true;
}

}  // namespace

InvertedIndex::InvertedIndex(Tokenizer tokenizer) : tokenizer_(std::move(tokenizer)) {}

void InvertedIndex::add_document(uint32_t doc_id, std::string name, std::string content) {
    auto tokens = tokenizer_.tokenize(content, true);

    // Group positions per unique term in this document
    std::unordered_map<std::string, std::vector<uint32_t>> doc_terms;
    doc_terms.reserve(tokens.size());
    for (const auto& tok : tokens) {
        doc_terms[tok.term].push_back(tok.position);
    }

    for (auto& [term, positions] : doc_terms) {
        postings_[term].push_back(Posting{doc_id, std::move(positions)});
    }

    uint32_t doc_len = static_cast<uint32_t>(tokens.size());
    total_tokens_ += doc_len;
    docs_[doc_id] = DocumentInfo{doc_id, std::move(name), doc_len, std::move(content)};
    all_doc_ids_.push_back(doc_id);
}

size_t InvertedIndex::build_from_directory(const std::filesystem::path& dir) {
    if (!std::filesystem::exists(dir) || !std::filesystem::is_directory(dir)) {
        return 0;
    }

    struct Entry {
        uint32_t sort_id;
        bool has_num;
        std::filesystem::path path;
    };

    std::vector<Entry> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        if (entry.path().extension() != ".txt") continue;
        uint32_t num = 0;
        bool is_num = try_parse_uint(entry.path().stem().string(), num);
        files.push_back(Entry{num, is_num, entry.path()});
    }

    std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) {
        if (a.has_num != b.has_num) return a.has_num;
        if (a.has_num && a.sort_id != b.sort_id) return a.sort_id < b.sort_id;
        return a.path.filename().string() < b.path.filename().string();
    });

    uint32_t fallback_id = 1;
    for (const auto& f : files) {
        std::ifstream in(f.path, std::ios::binary);
        if (!in.is_open()) continue;
        std::ostringstream ss;
        ss << in.rdbuf();
        uint32_t doc_id = f.has_num ? f.sort_id : fallback_id++;
        while (docs_.find(doc_id) != docs_.end()) {
            doc_id = fallback_id++;
        }
        add_document(doc_id, f.path.filename().string(), ss.str());
    }

    finalize();
    return docs_.size();
}

void InvertedIndex::finalize() {
    std::sort(all_doc_ids_.begin(), all_doc_ids_.end());
    for (auto& kv : postings_) {
        auto& plist = kv.second;
        std::sort(plist.begin(), plist.end(), [](const Posting& a, const Posting& b) {
            return a.doc_id < b.doc_id;
        });
    }
    avg_doc_length_ =
        docs_.empty() ? 0.0 : static_cast<double>(total_tokens_) / static_cast<double>(docs_.size());
}

const DocumentInfo* InvertedIndex::get_document(uint32_t doc_id) const {
    auto it = docs_.find(doc_id);
    return it == docs_.end() ? nullptr : &it->second;
}

const std::vector<Posting>* InvertedIndex::get_postings(const std::string& stemmed_term) const {
    auto it = postings_.find(stemmed_term);
    return it == postings_.end() ? nullptr : &it->second;
}

std::vector<uint32_t> InvertedIndex::match_phrase(
    const std::vector<std::pair<std::string, uint32_t>>& phrase_terms) const {
    if (phrase_terms.empty()) return {};

    // Fetch posting lists for every indexed term in the phrase
    std::vector<const std::vector<Posting>*> lists;
    lists.reserve(phrase_terms.size());
    for (const auto& entry : phrase_terms) {
        const auto* plist = get_postings(entry.first);
        if (!plist || plist->empty()) return {};
        lists.push_back(plist);
    }

    if (lists.size() == 1) {
        std::vector<uint32_t> res;
        res.reserve(lists[0]->size());
        for (const auto& p : *lists[0]) res.push_back(p.doc_id);
        return res;
    }

    // Intersect doc_ids first, then verify exact relative offsets
    std::vector<uint32_t> matches;
    std::vector<size_t> cursors(lists.size(), 0);
    const uint32_t base_offset = phrase_terms[0].second;

    while (true) {
        uint32_t first_doc = (*lists[0])[cursors[0]].doc_id;
        uint32_t max_doc = first_doc;
        bool all_equal = true;

        for (size_t i = 1; i < lists.size(); ++i) {
            uint32_t d = (*lists[i])[cursors[i]].doc_id;
            if (d != first_doc) all_equal = false;
            if (d > max_doc) max_doc = d;
        }

        if (all_equal) {
            const auto& base_positions = (*lists[0])[cursors[0]].positions;
            bool found = false;
            for (uint32_t pos : base_positions) {
                bool chain_ok = true;
                for (size_t k = 1; k < lists.size(); ++k) {
                    const uint32_t rel = phrase_terms[k].second - base_offset;
                    const auto& next_pos = (*lists[k])[cursors[k]].positions;
                    if (!std::binary_search(next_pos.begin(), next_pos.end(), pos + rel)) {
                        chain_ok = false;
                        break;
                    }
                }
                if (chain_ok) {
                    found = true;
                    break;
                }
            }
            if (found) matches.push_back(first_doc);

            for (size_t i = 0; i < lists.size(); ++i) {
                if (++cursors[i] >= lists[i]->size()) return matches;
            }
        } else {
            for (size_t i = 0; i < lists.size(); ++i) {
                while (cursors[i] < lists[i]->size() && (*lists[i])[cursors[i]].doc_id < max_doc) {
                    ++cursors[i];
                }
                if (cursors[i] >= lists[i]->size()) return matches;
            }
        }
    }
}

std::vector<uint32_t> InvertedIndex::match_proximity(
    const std::string& term_a,
    const std::string& term_b,
    uint32_t max_gap) const {
    const auto* list_a = get_postings(term_a);
    const auto* list_b = get_postings(term_b);
    if (!list_a || !list_b) return {};

    // max_gap intervening words => |pos_a - pos_b| <= max_gap + 1
    const uint32_t max_dist = max_gap + 1;
    std::vector<uint32_t> matches;
    size_t ia = 0;
    size_t ib = 0;

    while (ia < list_a->size() && ib < list_b->size()) {
        uint32_t da = (*list_a)[ia].doc_id;
        uint32_t db = (*list_b)[ib].doc_id;
        if (da == db) {
            const auto& pa = (*list_a)[ia].positions;
            const auto& pb = (*list_b)[ib].positions;
            size_t x = 0;
            size_t y = 0;
            bool ok = false;
            while (x < pa.size() && y < pb.size()) {
                uint32_t diff = pa[x] > pb[y] ? (pa[x] - pb[y]) : (pb[y] - pa[x]);
                if (diff > 0 && diff <= max_dist) {
                    ok = true;
                    break;
                }
                if (pa[x] < pb[y]) ++x;
                else ++y;
            }
            if (ok) matches.push_back(da);
            ++ia;
            ++ib;
        } else if (da < db) {
            ++ia;
        } else {
            ++ib;
        }
    }

    return matches;
}

double InvertedIndex::bm25_score(
    uint32_t doc_id,
    const std::vector<std::string>& stemmed_terms,
    double k1,
    double b) const {
    const DocumentInfo* doc = get_document(doc_id);
    if (!doc || docs_.empty() || avg_doc_length_ <= 0.0) return 0.0;

    const double N = static_cast<double>(docs_.size());
    const double dl = static_cast<double>(doc->length);
    double score = 0.0;

    std::unordered_set<std::string> unique_terms(stemmed_terms.begin(), stemmed_terms.end());
    for (const auto& term : unique_terms) {
        const auto* plist = get_postings(term);
        if (!plist || plist->empty()) continue;

        auto it = std::lower_bound(
            plist->begin(), plist->end(), doc_id,
            [](const Posting& p, uint32_t id) { return p.doc_id < id; });
        if (it == plist->end() || it->doc_id != doc_id) continue;

        const double df = static_cast<double>(plist->size());
        const double tf = static_cast<double>(it->tf());
        const double idf = std::log((N - df + 0.5) / (df + 0.5) + 1.0);
        const double denom = tf + k1 * (1.0 - b + b * (dl / avg_doc_length_));
        score += idf * ((tf * (k1 + 1.0)) / denom);
    }

    return score;
}

std::vector<SearchHit> InvertedIndex::rank_bm25(
    const std::vector<std::string>& stemmed_terms,
    const std::vector<uint32_t>* candidates,
    size_t top_k,
    double k1,
    double b) const {
    std::vector<uint32_t> pool;
    if (candidates != nullptr) {
        pool = *candidates;
    } else {
        std::unordered_set<uint32_t> seen;
        for (const auto& term : stemmed_terms) {
            const auto* plist = get_postings(term);
            if (!plist) continue;
            for (const auto& p : *plist) {
                if (seen.insert(p.doc_id).second) {
                    pool.push_back(p.doc_id);
                }
            }
        }
    }

    std::vector<SearchHit> hits;
    hits.reserve(pool.size());
    for (uint32_t doc_id : pool) {
        double s = bm25_score(doc_id, stemmed_terms, k1, b);
        hits.push_back(SearchHit{doc_id, s, {}});
    }

    std::sort(hits.begin(), hits.end(), [](const SearchHit& a, const SearchHit& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.doc_id < b.doc_id;
    });

    if (top_k > 0 && hits.size() > top_k) {
        hits.resize(top_k);
    }

    for (auto& hit : hits) {
        hit.snippet = make_snippet(hit.doc_id, stemmed_terms);
    }

    return hits;
}

std::string InvertedIndex::make_snippet(
    uint32_t doc_id,
    const std::vector<std::string>& stemmed_terms,
    size_t max_chars) const {
    const DocumentInfo* doc = get_document(doc_id);
    if (!doc || doc->content.empty()) return {};

    // Normalize whitespace to single spaces for crisp terminal output
    std::string flat;
    flat.reserve(doc->content.size());
    bool prev_space = true;
    for (unsigned char ch : doc->content) {
        if (ch == '\r' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!prev_space) {
                flat.push_back(' ');
                prev_space = true;
            }
        } else {
            flat.push_back(static_cast<char>(ch));
            prev_space = false;
        }
    }
    if (!flat.empty() && flat.back() == ' ') flat.pop_back();

    std::unordered_set<std::string> targets(stemmed_terms.begin(), stemmed_terms.end());
    auto tokens = tokenizer_.tokenize(flat, false);

    size_t focus = 0;
    for (const auto& tok : tokens) {
        if (targets.find(tok.term) != targets.end()) {
            focus = tok.byte_offset;
            break;
        }
    }

    size_t win_start = focus > max_chars / 3 ? focus - max_chars / 3 : 0;
    if (win_start > 0) {
        size_t sp = flat.find(' ', win_start);
        if (sp != std::string::npos && sp < focus) win_start = sp + 1;
    }
    size_t win_end = std::min(flat.size(), win_start + max_chars);
    if (win_end < flat.size()) {
        size_t sp = flat.rfind(' ', win_end);
        if (sp != std::string::npos && sp > win_start + 30) win_end = sp;
    }

    // Highlight matching terms inside [win_start, win_end) with [brackets]
    std::string out;
    if (win_start > 0) out += "...";
    size_t cursor = win_start;
    for (const auto& tok : tokens) {
        size_t ts = tok.byte_offset;
        size_t te = ts + tok.byte_length;
        if (te <= win_start) continue;
        if (ts >= win_end) break;
        if (targets.find(tok.term) != targets.end() && ts >= cursor && te <= win_end) {
            out.append(flat, cursor, ts - cursor);
            out.push_back('[');
            out.append(flat, ts, tok.byte_length);
            out.push_back(']');
            cursor = te;
        }
    }
    if (cursor < win_end) {
        out.append(flat, cursor, win_end - cursor);
    }
    if (win_end < flat.size()) out += "...";
    return out;
}

IndexStats InvertedIndex::stats() const {
    size_t posting_count = 0;
    for (const auto& kv : postings_) {
        posting_count += kv.second.size();
    }
    return IndexStats{
        docs_.size(),
        postings_.size(),
        posting_count,
        total_tokens_,
        avg_doc_length_,
    };
}

bool InvertedIndex::save_binary(const std::filesystem::path& path) const {
    std::ofstream os(path, std::ios::binary);
    if (!os.is_open()) return false;

    os.write(kMagic, sizeof(kMagic));

    uint32_t doc_count = static_cast<uint32_t>(all_doc_ids_.size());
    write_pod(os, doc_count);
    for (uint32_t id : all_doc_ids_) {
        const auto& d = docs_.at(id);
        write_pod(os, d.id);
        write_pod(os, d.length);
        write_str(os, d.name);
        write_str(os, d.content);
    }

    uint32_t vocab_count = static_cast<uint32_t>(postings_.size());
    write_pod(os, vocab_count);
    for (const auto& [term, plist] : postings_) {
        write_str(os, term);
        uint32_t pcount = static_cast<uint32_t>(plist.size());
        write_pod(os, pcount);
        for (const auto& p : plist) {
            write_pod(os, p.doc_id);
            uint32_t pos_count = static_cast<uint32_t>(p.positions.size());
            write_pod(os, pos_count);
            if (pos_count > 0) {
                os.write(
                    reinterpret_cast<const char*>(p.positions.data()),
                    static_cast<std::streamsize>(pos_count * sizeof(uint32_t)));
            }
        }
    }

    return static_cast<bool>(os);
}

bool InvertedIndex::load_binary(const std::filesystem::path& path) {
    std::ifstream is(path, std::ios::binary);
    if (!is.is_open()) return false;

    char magic[8] = {};
    if (!is.read(magic, sizeof(magic)) || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0) {
        return false;
    }

    docs_.clear();
    all_doc_ids_.clear();
    postings_.clear();
    total_tokens_ = 0;

    uint32_t doc_count = 0;
    if (!read_pod(is, doc_count)) return false;
    all_doc_ids_.reserve(doc_count);
    docs_.reserve(doc_count);

    for (uint32_t i = 0; i < doc_count; ++i) {
        DocumentInfo d;
        if (!read_pod(is, d.id) || !read_pod(is, d.length) ||
            !read_str(is, d.name) || !read_str(is, d.content)) {
            return false;
        }
        total_tokens_ += d.length;
        all_doc_ids_.push_back(d.id);
        docs_[d.id] = std::move(d);
    }

    uint32_t vocab_count = 0;
    if (!read_pod(is, vocab_count)) return false;
    postings_.reserve(vocab_count);

    for (uint32_t i = 0; i < vocab_count; ++i) {
        std::string term;
        uint32_t pcount = 0;
        if (!read_str(is, term) || !read_pod(is, pcount)) return false;

        std::vector<Posting> plist;
        plist.resize(pcount);
        for (uint32_t j = 0; j < pcount; ++j) {
            uint32_t pos_count = 0;
            if (!read_pod(is, plist[j].doc_id) || !read_pod(is, pos_count)) return false;
            plist[j].positions.resize(pos_count);
            if (pos_count > 0 &&
                !is.read(
                    reinterpret_cast<char*>(plist[j].positions.data()),
                    static_cast<std::streamsize>(pos_count * sizeof(uint32_t)))) {
                return false;
            }
        }
        postings_[std::move(term)] = std::move(plist);
    }

    avg_doc_length_ =
        docs_.empty() ? 0.0 : static_cast<double>(total_tokens_) / static_cast<double>(docs_.size());
    return true;
}

}  // namespace ir
