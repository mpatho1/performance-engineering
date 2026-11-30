#include <cstdint>
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv) {
  const uint64_t n = argc > 1
    ? std::strtoull(argv[1], nullptr, 10)
    : 1'000'000'000;
  uint64_t sum = 0;
  for (uint64_t i = 0; i < n; ++i) sum += i;
  std::printf("%llu\n",
    static_cast<unsigned long long>(sum));
}