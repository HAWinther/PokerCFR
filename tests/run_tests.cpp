// The test runner: the CFR solvers (Kuhn, Leduc, exact best responses), the razz games, abstractions and
// subgame solvers, and the multi-player razz rules.
// Build and run with CMake:   cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build && ctest --test-dir build
// or directly (PokerLibrary next to this folder):
//   g++ -std=c++20 -O2 -pthread -I../PokerLibrary -Icfr -Irazz -Itests tests/run_tests.cpp tests/second_translation_unit.cpp -o run_tests
#include <iostream>

#include "TestsCFR.h"
#include "TestsRazzMulti.h"

// Defined in second_translation_unit.cpp, which includes all the headers again.
// This makes sure the headers can be used from more than one .cpp file (no duplicate symbols).
int second_translation_unit_check();

int main() {
  if(second_translation_unit_check() != 1) return 1;
  TESTS::CFRTests::RunCFRTests();
  TESTS::RazzMultiTests::RunRazzMultiTests();
  std::cout << "ALL TESTS PASSED\n";
  return 0;
}
