// Replays the logged orders through the golden model and compares every trade
// and the final book with what the engine reported.
//
// Usage: verifier <dir> [expected_orders]
// Exit code 0: the engine is correct. 1: it is not, with the reason on stderr.
#include "GoldenModel.h"
#include "Hash.h"
#include <cstdio>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

struct EngineOutput {
  std::vector<uint64_t> trade_hashes;
  uint64_t book_hash = 0;
};

class BinaryFile {
public:
  explicit BinaryFile(const std::string &path) : path_(path), file_(fopen(path.c_str(), "rb")) {
    if (file_ == nullptr)
      throw std::runtime_error("Could not open " + path_);
  }
  ~BinaryFile() { fclose(file_); }
  BinaryFile(const BinaryFile &) = delete;
  BinaryFile &operator=(const BinaryFile &) = delete;

  size_t Size() {
    fseek(file_, 0, SEEK_END);
    const long size = ftell(file_);
    rewind(file_);
    return static_cast<size_t>(size);
  }

  template <typename T> std::vector<T> Read(size_t count) {
    std::vector<T> values(count);
    if (fread(values.data(), sizeof(T), count, file_) != count)
      throw std::runtime_error("Unexpected end of " + path_);
    return values;
  }

private:
  std::string path_;
  FILE *file_;
};

std::vector<Order> ReadOrderLog(const std::string &path) {
  BinaryFile file(path);
  return file.Read<Order>(file.Size() / sizeof(Order));
}

// Per instrument: a count, that many hashes less one for trades, the book hash.
std::vector<EngineOutput> ReadEngineOutput(const std::string &path) {
  BinaryFile file(path);
  std::vector<EngineOutput> outputs(SHARD_COUNT);
  for (int instrument = 1; instrument <= NUM_INSTRUMENTS; ++instrument) {
    const uint64_t count = file.Read<uint64_t>(1).front();
    if (count == 0)
      throw std::runtime_error("No book hash for instrument " + std::to_string(instrument));
    EngineOutput &output = outputs[instrument];
    output.trade_hashes = file.Read<uint64_t>(count);
    output.book_hash = output.trade_hashes.back();
    output.trade_hashes.pop_back();
  }
  return outputs;
}

void CheckTrades(int instrument, const std::vector<Trade> &expected,
                 const std::vector<uint64_t> &actual_hashes) {
  const std::string where = " on instrument " + std::to_string(instrument);
  if (expected.size() != actual_hashes.size()) {
    throw std::runtime_error("Trade count mismatch" + where + ": the engine made " +
                             std::to_string(actual_hashes.size()) + " trades, expected " +
                             std::to_string(expected.size()));
  }
  for (size_t i = 0; i < expected.size(); ++i) {
    const Trade &trade = expected[i];
    const uint64_t hash = HashTrade(static_cast<uint16_t>(instrument), trade.maker_id,
                                    trade.taker_id, trade.quantity, trade.price);
    if (hash != actual_hashes[i]) {
      throw std::runtime_error(
          "Wrong trade #" + std::to_string(i + 1) + where + ": expected maker " +
          std::to_string(trade.maker_id) + ", taker " + std::to_string(trade.taker_id) +
          ", quantity " + std::to_string(trade.quantity) + ", price " +
          std::to_string(trade.price));
    }
  }
}

void CheckBook(int instrument, std::vector<Order> expected, uint64_t actual_hash) {
  if (HashSortedBook(expected) != actual_hash) {
    throw std::runtime_error("Wrong final book on instrument " + std::to_string(instrument) +
                             ": an order is missing, left over, or has the wrong quantity");
  }
}

void Verify(const std::string &dir, const char *expected_orders) {
  const std::vector<Order> orders = ReadOrderLog(dir + "/input_ledger.bin");
  if (orders.empty())
    throw std::runtime_error("The order log is empty");
  if (expected_orders != nullptr && orders.size() != std::stoull(expected_orders)) {
    throw std::runtime_error("The order log has " + std::to_string(orders.size()) +
                             " orders but the load generator sent " + expected_orders);
  }
  const std::vector<EngineOutput> outputs = ReadEngineOutput(dir + "/payload.bin");

  GoldenModel golden;
  for (const Order &order : orders)
    golden.ProcessOrder(order);

  for (int instrument = 1; instrument <= NUM_INSTRUMENTS; ++instrument) {
    CheckTrades(instrument, golden.Trades(instrument), outputs[instrument].trade_hashes);
    CheckBook(instrument, golden.RestingOrders(instrument), outputs[instrument].book_hash);
  }
  std::cout << "Verified " << orders.size() << " orders\n";
}

} // namespace

int main(int argc, char *argv[]) {
  if (argc < 2) {
    std::cerr << "Usage: verifier <dir> [expected_orders]\n";
    return 2;
  }
  try {
    Verify(argv[1], argc >= 3 ? argv[2] : nullptr);
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
}
