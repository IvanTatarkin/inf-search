#!/bin/sh
# Сборка программ и прогон автотестов (Linux / macOS).  Запуск: sh build_and_test.sh
set -e
cd "$(dirname "$0")"
mkdir -p bin
echo "== сборка"
g++ -O2 -std=c++17 -Wall -Wextra -o bin/tokenizer tokenizer/tokenizer.cpp
g++ -O2 -std=c++17 -Wall -Wextra -o bin/termfreq zipf/termfreq.cpp
g++ -O2 -std=c++17 -Wall -Wextra -o bin/indexer index/indexer.cpp
g++ -O2 -std=c++17 -Wall -Wextra -o bin/search search/search.cpp
# тесты ЛР3, ЛР4, ЛР5, ЛР7, ЛР8 на C++
for t in test_tokenizer_cli test_tokenizer test_termfreq_cli test_termfreq test_stemmer test_indexer_cli test_search_cli; do
    g++ -O2 -std=c++17 -Wall -Wextra -o "bin/$t" "tests/cpp/$t.cpp"
done
echo "== автотесты"
python3 tests/run_tests.py      # результат также пишется в tests/results.txt
