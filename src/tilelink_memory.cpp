#include "cute_verification/tilelink_memory.h"

#include <sstream>
#include <utility>

namespace cute {
namespace verification {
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

void TileLinkMemory::clear() {
  memory_.clear();
  clear_responses();
  write_active_ = false;
  last_error_.clear();
  cycle_ = 0;
  d_fire_count_ = 0;
}

void TileLinkMemory::clear_responses() {
  responses_.clear();
  has_driven_response_ = false;
  driven_response_ = 0;
  has_next_response_override_ = false;
  // A reset also abandons an incomplete multibeat Put; keep the backing
  // memory image, but never let pre-reset beat metadata affect a later request.
  write_active_ = false;
}

void TileLinkMemory::load(uint64_t address, const std::vector<uint8_t>& bytes) {
  for (size_t index = 0; index < bytes.size(); ++index) {
    write_byte(address + index, bytes[index]);
  }
}

void TileLinkMemory::store(uint64_t address, const std::vector<uint8_t>& bytes) {
  load(address, bytes);
}

std::vector<uint8_t> TileLinkMemory::read(uint64_t address, size_t size) const {
  std::vector<uint8_t> result(size, 0);
  for (size_t index = 0; index < size; ++index) result[index] = read_byte(address + index);
  return result;
}

uint8_t TileLinkMemory::read_byte(uint64_t address) const {
  const auto found = memory_.find(address);
  return found == memory_.end() ? 0 : found->second;
}

void TileLinkMemory::write_byte(uint64_t address, uint8_t value) {
  memory_[address] = value;
}

void TileLinkMemory::set_error(std::string message) {
  if (last_error_.empty()) last_error_ = std::move(message);
}

TileLinkD TileLinkMemory::drive_response() {
  if (!has_driven_response_) {
    for (size_t index = 0; index < responses_.size(); ++index) {
      if (responses_[index].ready_cycle <= cycle_) {
        driven_response_ = index;
        has_driven_response_ = true;
        break;
      }
    }
  }

  TileLinkD result;
  if (!has_driven_response_) return result;
  const Response& response = responses_[driven_response_];
  result.valid = true;
  result.opcode = response.opcode;
  result.param = response.param;
  result.size = response.size;
  result.source = response.source;
  result.ame_index = response.ame_index;
  result.data = response.data;
  return result;
}

void TileLinkMemory::observe(const TileLinkA& request, bool d_ready) {
  ++cycle_;
  if (has_driven_response_ && d_ready) {
    responses_.erase(responses_.begin() + static_cast<std::ptrdiff_t>(driven_response_));
    has_driven_response_ = false;
    ++d_fire_count_;
  }
  if (!request.valid) return;

  const TileLinkResponseOverride response_override = next_response_override_;
  const bool use_response_override = has_next_response_override_;
  has_next_response_override_ = false;

  Response response;
  response.size = request.size;
  response.source = request.source;
  response.ame_index = request.ame_index;
  response.ready_cycle = cycle_ +
      (use_response_override && response_override.has_delay
           ? response_override.delay
           : response_latency_ + request.source * response_source_delay_);

  if (use_response_override && response_override.suppress) return;

  if (request.opcode == kGet) {
    for (size_t beat = 0; beat < transfer_beats(request.size); ++beat) {
      Response data_response = response;
      data_response.opcode = kAccessAckData;
      for (size_t byte = 0; byte < kBeatBytes; ++byte) {
        data_response.data[byte / 4] |= static_cast<uint32_t>(
            read_byte(request.address + beat * kBeatBytes + byte)) << ((byte % 4) * 8);
      }
      responses_.push_back(data_response);
    }
    return;
  }

  if (request.opcode != kPutFullData && request.opcode != kPutPartialData) {
    std::ostringstream message;
    message << "unsupported TileLink A opcode " << static_cast<unsigned>(request.opcode);
    set_error(message.str());
    return;
  }

  if (!write_active_) {
    write_transaction_.opcode = request.opcode;
    write_transaction_.size = request.size;
    write_transaction_.source = request.source;
    write_transaction_.ame_index = request.ame_index;
    write_transaction_.address = request.address;
    write_transaction_.beat = 0;
    write_transaction_.beats = transfer_beats(request.size);
    write_active_ = true;
  }
  WriteTransaction& transaction = write_transaction_;
  if (transaction.opcode != request.opcode || transaction.size != request.size ||
      transaction.source != request.source ||
      transaction.ame_index != request.ame_index ||
      transaction.address != request.address) {
    set_error("TileLink multibeat Put changed metadata before its final beat");
    write_active_ = false;
    return;
  }

  for (size_t byte = 0; byte < kBeatBytes; ++byte) {
    if (request.opcode == kPutFullData || ((request.mask >> byte) & 1u)) {
      const uint32_t word = request.data[byte / 4];
      write_byte(request.address + transaction.beat * kBeatBytes + byte,
                 static_cast<uint8_t>(word >> ((byte % 4) * 8)));
    }
  }
  if (++transaction.beat == transaction.beats) {
    response.opcode = kAccessAck;
    response.ame_index = transaction.ame_index;
    responses_.push_back(response);
    write_active_ = false;
  }
}

}  // namespace verification
}  // namespace cute
