# Boolean Retrieval Model

A zero-dependency C++20 positional inverted-index search engine supporting nested Boolean queries, exact phrase search, proximity matching, Okapi BM25 ranking, and binary index persistence over a corpus of 448 research paper abstracts.

This started out as a university Information Retrieval assignment written in a single 1,500-line Windows-only `.cpp` file with hardcoded 3-term `if/else` chains and manually zipped `.rar` dependencies. I refactored it into a portable C++20 library and CLI with a proper recursive-descent query parser, built-in Porter stemmer, BM25 ranking, unit tests, and a CMake build.

## Features

- **Positional inverted index**: maps normalized, Porter-stemmed terms to sorted posting lists storing `(doc_id, positions[])`, with stopword filtering that still preserves original token gaps for accurate phrase and proximity matching.
- **Recursive-descent Boolean AST parser**: handles arbitrary nesting, parentheses, and standard precedence (`NOT` > `AND` > `OR`), plus quoted phrases (`"neural network"`) and both inline (`data /3 mining`) and legacy (`data mining /3`) proximity queries.
- **Okapi BM25 ranking**: scores matching documents with BM25 (`k1 = 1.5, b = 0.75`) for both free-text queries and Boolean-filtered result sets, paired with highlighted context snippets.
- **Self-contained Porter stemmer**: pure C++20 implementation of the Porter (1980) algorithm with no external stemming archive to unzip.
- **Binary index persistence**: serialize the built index (`--save-index`) and reload it directly (`--load-index`) without re-parsing the text corpus.
- **Cross-platform CMake build & unit tests**: compiles cleanly with GCC, Clang, and MSVC, with `CTest` coverage for stemming, Boolean precedence, De Morgan's laws, phrase/proximity matching, BM25 ranking, and binary round-trip serialization.

## Build and test

Requires CMake 3.16+ and any C++20 compiler (GCC, Clang, or MSVC).

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure -C Release
```

## Usage

### Interactive REPL

```bash
./build/brm
```

Examples at the `brm>` prompt:

```text
brm> (neural OR genetic) AND network AND NOT hardware
brm> "information retrieval"
brm> data /3 mining
brm> machine learning classification
```

REPL commands: `:mode auto|boolean|bm25`, `:explain` (prints the parsed AST), `:quit`.

### One-shot CLI & binary index

```bash
# Run a single Boolean query with AST trace
./build/brm --explain --top 5 --query "(neural OR genetic) AND network AND NOT hardware"

# Save a binary index and query from it directly
./build/brm --save-index build/corpus.bin --query "\"neural network\""
./build/brm --load-index build/corpus.bin --query "data /3 mining"

# Run the built-in query latency benchmark across the 448-abstract corpus
./build/brm --benchmark
```

## Query syntax

| Type | Example | Behavior |
| :--- | :--- | :--- |
| Boolean | `(neural OR deep) AND NOT hardware` | Arbitrary nesting; precedence `NOT` > `AND` > `OR` (`!`, `&&`, `\|\|` also accepted) |
| Phrase | `"word alignment"` | Exact positional match (handles stopwords inside phrases via relative offsets) |
| Proximity | `data /3 mining` or `data mining /3` | Terms appearing within at most 3 intervening words (either order) |
| Free text | `spectral learning ensemble` | Ranked via Okapi BM25 in `auto` or `bm25` mode |
