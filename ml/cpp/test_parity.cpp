// Host-side check that the C++ feature extraction == Python (ml/features.py).
// Build & run (from ml/):
//   python train_model.py            # writes out/model_data.h and out/parity_vectors.csv
//   g++ -std=c++17 -I out -I cpp cpp/test_parity.cpp -o out/test_parity && ./out/test_parity out/parity_vectors.csv
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "fall_features.h"

struct Sample { float ax, ay, az; };

static std::vector<float> parse_f(const std::string &s) {
  std::vector<float> v; std::stringstream ss(s); std::string t;
  while (std::getline(ss, t, ',')) v.push_back(std::stof(t));
  return v;
}

int main(int argc, char **argv) {
  if (argc < 2) { puts("usage: test_parity parity_vectors.csv"); return 2; }
  std::ifstream in(argv[1]); std::string line; int rows = 0, bad = 0, qbad = 0;
  double maxrel = 0;
  while (std::getline(in, line)) {
    size_t p1 = line.find('|'), p2 = line.find('|', p1 + 1);
    auto raw = parse_f(line.substr(0, p1)), exp = parse_f(line.substr(p1 + 1, p2 - p1 - 1)), expq = parse_f(line.substr(p2 + 1));
    Sample w[kWindowSize];
    for (int i = 0; i < kWindowSize; i++) w[i] = {raw[3 * i], raw[3 * i + 1], raw[3 * i + 2]};
    float f[kMaxFeatures]; int8_t q[kMaxFeatures];
    extractFeatures(w, f); quantizeFeatures(f, q);
    for (int k = 0; k < kNumFeatures; k++) {
      double rel = fabs(f[k] - exp[k]) / (1.0 + fabs(exp[k]));
      if (rel > maxrel) maxrel = rel;
      if (rel > 1e-3) { printf("row %d feature %d: C++ %.6f vs Python %.6f\n", rows, k, f[k], exp[k]); bad++; }
      if (abs((int)q[k] - (int)expq[k]) > 1) { printf("row %d quant %d: C++ %d vs Python %d\n", rows, k, q[k], (int)expq[k]); qbad++; }
    }
    rows++;
  }
  printf("%d windows, %d features each: max relative error %.2e, %d feature mismatches, %d quantisation mismatches -> %s\n",
         rows, kNumFeatures, maxrel, bad, qbad, (bad || qbad || rows == 0) ? "FAIL" : "PASS");
  return (bad || qbad || rows == 0) ? 1 : 0;
}
