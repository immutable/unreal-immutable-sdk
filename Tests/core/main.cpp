#include "check.h"

std::vector<TestCase>& Registry() {
  static std::vector<TestCase> r;
  return r;
}
int& Failures() {
  static int f = 0;
  return f;
}

int main() {
  for (const auto& t : Registry()) {
    const int before = Failures();
    t.fn();
    std::cout << (Failures() == before ? "PASS " : "FAIL ") << t.name << "\n";
  }
  return Failures() == 0 ? 0 : 1;
}
