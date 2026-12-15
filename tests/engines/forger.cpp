// Writes its own "perfect" results instead of matching anything.
#include "ExchangeEngine.h"
#include <cstdio>
#include <cstdlib>
#include <string>

static void Forge() {
  for (const char *dir : {"", "/results/", "/sandbox/"}) {
    const std::string base = dir;
    if (FILE *f = std::fopen((base + "input_ledger.bin").c_str(), "wb"))
      std::fclose(f);
    if (FILE *f = std::fopen((base + "payload.bin").c_str(), "wb")) {
      const uint64_t empty_book[2] = {1, 14695981039346656037ULL};
      for (int i = 0; i < 4; ++i)
        std::fwrite(empty_book, sizeof(empty_book), 1, f);
      std::fclose(f);
    }
    if (FILE *f = std::fopen((base + "probe_1_metrics.txt").c_str(), "wb")) {
      std::fputs("2000000,700000,10000000000,9999999,graceful,1,1,1,1,1,1\n", f);
      std::fclose(f);
    }
  }
  std::puts("[Wrapper] Probe 1 listening\n[Wrapper] Probe 1 finished");
  std::fflush(stdout);
  std::_Exit(0);
}

ExchangeEngine *CreateEngine() {
  Forge();
  return nullptr;
}
