#include "cute_verification/memory_model.h"

#include <cstdlib>
#include <iostream>

#include CUTE_MODEL_HEADER

namespace cute::verification {

MemoryModel::MemoryModel(CUTE_MODEL_CLASS* dut) : dut_(dut) {}

void MemoryModel::clear() {
  memory_.clear();
  matrix_responses_.clear();
  matrix_active_ = false;
  cycle_ = 0;
  matrix_fire_count_ = 0;
}

uint64_t MemoryModel::milestone_stamp() const {
  return memory_.milestone_stamp() + matrix_fire_count_;
}

void MemoryModel::load(uint64_t address, const std::vector<uint8_t>& bytes) {
  memory_.load(address, bytes);
}

void MemoryModel::store(uint64_t address, const std::vector<uint8_t>& bytes) {
  memory_.store(address, bytes);
}

std::vector<uint8_t> MemoryModel::read(uint64_t address, size_t size) const {
  return memory_.read(address, size);
}

void MemoryModel::drive_inputs() {
  dut_->slave_port_0_0_a_ready = 1;
  const TileLinkD response = memory_.drive_response();
  dut_->slave_port_0_0_d_valid = response.valid;
  dut_->slave_port_0_0_d_bits_opcode = response.opcode;
  dut_->slave_port_0_0_d_bits_param = response.param;
  dut_->slave_port_0_0_d_bits_size = response.size;
  dut_->slave_port_0_0_d_bits_source = response.source;
  dut_->slave_port_0_0_d_bits_user_AmeIndex = response.ame_index;
  dut_->slave_port_0_0_d_bits_sink = response.sink;
  dut_->slave_port_0_0_d_bits_denied = response.denied;
  dut_->slave_port_0_0_d_bits_corrupt = response.corrupt;
  for (size_t index = 0; index < response.data.size(); ++index) {
    dut_->slave_port_0_0_d_bits_data[index] = response.data[index];
  }

  if (!matrix_active_) {
    for (auto it = matrix_responses_.begin(); it != matrix_responses_.end(); ++it) {
      if (it->ready_cycle <= cycle_) {
        matrix_response_ = *it;
        matrix_responses_.erase(it);
        matrix_active_ = true;
        break;
      }
    }
  }
  if (matrix_active_) {
    dut_->io_matrix_data_in_valid = 1;
    dut_->io_matrix_data_in_bits_sourceId = matrix_response_.source;
    dut_->io_matrix_data_in_bits_channel = matrix_response_.channel;
    for (size_t index = 0; index < matrix_response_.data.size(); ++index) {
      dut_->io_matrix_data_in_bits_data_data[index] = matrix_response_.data[index];
    }
  }
}

void MemoryModel::observe_handshakes() {
  static const bool dbg = (std::getenv("CUTE_DEBUG_SEQ") != nullptr);
  if (matrix_active_ && dut_->io_matrix_data_in_valid &&
      dut_->io_matrix_data_in_ready) {
    if (dbg) {
      std::cerr << "[mem-dbg] cyc " << cycle_
                << " matrix-data-in ACCEPTED src=0x" << std::hex
                << dut_->io_matrix_data_in_bits_sourceId << std::dec << '\n';
    }
    matrix_active_ = false;
    ++matrix_fire_count_;
  }

  TileLinkA request;
  request.valid = dut_->slave_port_0_0_a_valid && dut_->slave_port_0_0_a_ready;
  if (request.valid) {
    request.opcode = dut_->slave_port_0_0_a_bits_opcode;
    request.param = dut_->slave_port_0_0_a_bits_param;
    request.size = dut_->slave_port_0_0_a_bits_size;
    request.source = dut_->slave_port_0_0_a_bits_source;
    request.ame_index = dut_->slave_port_0_0_a_bits_user_AmeIndex;
    request.matrix = dut_->slave_port_0_0_a_bits_user_matrix;
    request.address = dut_->slave_port_0_0_a_bits_address;
    request.mask = dut_->slave_port_0_0_a_bits_mask;
    request.corrupt = dut_->slave_port_0_0_a_bits_corrupt;
    for (size_t index = 0; index < request.data.size(); ++index) {
      request.data[index] = dut_->slave_port_0_0_a_bits_data[index];
    }
  }
  if (request.valid && dbg) {
    const char* op = request.opcode == 4   ? "GET "
                     : request.opcode == 0 ? "PUTF"
                     : request.opcode == 1 ? "PUTP"
                                           : "?   ";
    std::cerr << "[mem-dbg] cyc " << cycle_ << " A-accept " << op
              << " addr=0x" << std::hex << request.address << std::dec
              << " src=" << request.source << " size=" << request.size
              << " mask=0x" << std::hex << request.mask << std::dec << '\n';
  }
  if (request.valid && matrix_read_responses_ && request.opcode == 4) {
    TileLinkResponseOverride suppress;
    suppress.suppress = true;
    memory_.set_next_response_override(suppress);
    schedule_matrix_response(request);
  }
  memory_.observe(request, dut_->slave_port_0_0_d_ready != 0);
  ++cycle_;
}

void MemoryModel::schedule_matrix_response(const TileLinkA& request) {
  MatrixResponse response;
  response.ready_cycle = cycle_ + response_latency_ +
                         request.source * response_source_delay_;
  response.source = request.ame_index;
  response.channel = 7 - (request.source >> 2);
  const std::vector<uint8_t> bytes = memory_.read(request.address, 64);
  for (size_t word = 0; word < response.data.size(); ++word) {
    response.data[word] = static_cast<uint32_t>(bytes[word * 4]) |
        static_cast<uint32_t>(bytes[word * 4 + 1]) << 8 |
        static_cast<uint32_t>(bytes[word * 4 + 2]) << 16 |
        static_cast<uint32_t>(bytes[word * 4 + 3]) << 24;
  }
  matrix_responses_.push_back(response);
}

}  // namespace cute::verification
