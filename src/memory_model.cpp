#include "cute_verification/memory_model.h"

#include <algorithm>
#include <sstream>

#include "VTestTop.h"

namespace cute::verification {
namespace {
constexpr uint8_t kPutFullData = 0;
constexpr uint8_t kPutPartialData = 1;
constexpr uint8_t kGet = 4;
constexpr uint8_t kAccessAck = 0;
constexpr uint8_t kAccessAckData = 1;

size_t transfer_beats(uint8_t size) {
  constexpr unsigned kBeatShift = 5;
  return size <= kBeatShift ? 1u : size_t{1} << (size - kBeatShift);
}
}  // namespace

MemoryModel::MemoryModel(VTestTop* dut) : dut_(dut) {}

void MemoryModel::clear() {
  memory_.clear();
  responses_.clear();
  driven_response_.reset();
  write_transaction_.reset();
  last_error_.clear();
  cycle_ = 0;
}

void MemoryModel::load(uint64_t address, const std::vector<uint8_t>& bytes) {
  for (size_t i = 0; i < bytes.size(); ++i) write_byte(address + i, bytes[i]);
}

void MemoryModel::store(uint64_t address, const std::vector<uint8_t>& bytes) {
  load(address, bytes);
}

std::vector<uint8_t> MemoryModel::read(uint64_t address, size_t size) const {
  std::vector<uint8_t> result(size, 0);
  for (size_t i = 0; i < size; ++i) {
    const auto it = memory_.find(address + i);
    if (it != memory_.end()) result[i] = it->second;
  }
  return result;
}

uint8_t MemoryModel::read_byte(uint64_t address) const {
  const auto it = memory_.find(address);
  return it == memory_.end() ? 0 : it->second;
}

void MemoryModel::write_byte(uint64_t address, uint8_t value) {
  memory_[address] = value;
}

void MemoryModel::set_error(std::string message) {
  if (last_error_.empty()) last_error_ = std::move(message);
}

void MemoryModel::drive_inputs() {
  dut_->slave_port_0_0_a_ready = 1;
  if (!driven_response_) {
    for (size_t index = 0; index < responses_.size(); ++index) {
      if (responses_[index].ready_cycle <= cycle_) {
        driven_response_ = index;
        break;
      }
    }
  }
  if (!driven_response_) {
    dut_->slave_port_0_0_d_valid = 0;
    dut_->slave_port_0_0_d_bits_opcode = 0;
    dut_->slave_port_0_0_d_bits_param = 0;
    dut_->slave_port_0_0_d_bits_size = 0;
    dut_->slave_port_0_0_d_bits_source = 0;
    dut_->slave_port_0_0_d_bits_sink = 0;
    dut_->slave_port_0_0_d_bits_denied = 0;
    dut_->slave_port_0_0_d_bits_corrupt = 0;
    for (size_t i = 0; i < 8; ++i) dut_->slave_port_0_0_d_bits_data[i] = 0;
    return;
  }
  const Response& response = responses_[*driven_response_];
  dut_->slave_port_0_0_d_valid = 1;
  dut_->slave_port_0_0_d_bits_opcode = response.opcode;
  dut_->slave_port_0_0_d_bits_param = response.param;
  dut_->slave_port_0_0_d_bits_size = response.size;
  dut_->slave_port_0_0_d_bits_source = response.source;
  dut_->slave_port_0_0_d_bits_sink = 0;
  dut_->slave_port_0_0_d_bits_denied = 0;
  dut_->slave_port_0_0_d_bits_corrupt = 0;
  for (size_t i = 0; i < response.data.size(); ++i) {
    dut_->slave_port_0_0_d_bits_data[i] = response.data[i];
  }
}

void MemoryModel::observe_handshakes() {
  ++cycle_;
  if (dut_->slave_port_0_0_d_valid && dut_->slave_port_0_0_d_ready &&
      driven_response_) {
    responses_.erase(responses_.begin() + static_cast<std::ptrdiff_t>(*driven_response_));
    driven_response_.reset();
  }

  if (!dut_->slave_port_0_0_a_valid || !dut_->slave_port_0_0_a_ready) return;

  const uint8_t opcode = dut_->slave_port_0_0_a_bits_opcode;
  const uint64_t address = dut_->slave_port_0_0_a_bits_address;
  const uint8_t source = dut_->slave_port_0_0_a_bits_source;
  const uint8_t size = dut_->slave_port_0_0_a_bits_size;
  Response response;
  response.size = size;
  response.source = source;
  response.ready_cycle = cycle_ + response_latency_ +
                         source * response_source_delay_;

  if (opcode == kGet) {
    for (size_t beat = 0; beat < transfer_beats(size); ++beat) {
      Response data_response = response;
      data_response.opcode = kAccessAckData;
      for (size_t byte = 0; byte < kBeatBytes; ++byte) {
        const uint8_t value = read_byte(address + beat * kBeatBytes + byte);
        data_response.data[byte / 4] |=
            static_cast<uint32_t>(value) << ((byte % 4) * 8);
      }
      responses_.push_back(data_response);
    }
  } else if (opcode == kPutFullData || opcode == kPutPartialData) {
    if (!write_transaction_) {
      write_transaction_ = WriteTransaction{opcode, size, source, address, 0,
                                            transfer_beats(size)};
    }
    auto& transaction = *write_transaction_;
    if (transaction.opcode != opcode || transaction.size != size ||
        transaction.source != source || transaction.address != address) {
      set_error("TileLink multibeat Put changed metadata before its final beat");
      write_transaction_.reset();
      return;
    }
    const uint32_t mask = dut_->slave_port_0_0_a_bits_mask;
    for (size_t byte = 0; byte < kBeatBytes; ++byte) {
      if (opcode == kPutFullData || ((mask >> byte) & 1u)) {
        const uint32_t word = dut_->slave_port_0_0_a_bits_data[byte / 4];
        write_byte(address + transaction.beat * kBeatBytes + byte,
                   static_cast<uint8_t>(word >> ((byte % 4) * 8)));
      }
    }
    ++transaction.beat;
    if (transaction.beat == transaction.beats) {
      response.opcode = kAccessAck;
      responses_.push_back(response);
      write_transaction_.reset();
    }
  } else {
    std::ostringstream message;
    message << "unsupported TileLink A opcode " << static_cast<unsigned>(opcode);
    set_error(message.str());
    return;
  }
}

}  // namespace cute::verification
