#include "cute_verification/memory_model.h"

#include "VTestTop.h"

namespace cute::verification {

MemoryModel::MemoryModel(VTestTop* dut) : dut_(dut) {}

void MemoryModel::clear() { memory_.clear(); }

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
  dut_->slave_port_0_0_d_bits_sink = response.sink;
  dut_->slave_port_0_0_d_bits_denied = response.denied;
  dut_->slave_port_0_0_d_bits_corrupt = response.corrupt;
  for (size_t index = 0; index < response.data.size(); ++index) {
    dut_->slave_port_0_0_d_bits_data[index] = response.data[index];
  }
}

void MemoryModel::observe_handshakes() {
  TileLinkA request;
  request.valid = dut_->slave_port_0_0_a_valid && dut_->slave_port_0_0_a_ready;
  if (request.valid) {
    request.opcode = dut_->slave_port_0_0_a_bits_opcode;
    request.param = dut_->slave_port_0_0_a_bits_param;
    request.size = dut_->slave_port_0_0_a_bits_size;
    request.source = dut_->slave_port_0_0_a_bits_source;
    request.address = dut_->slave_port_0_0_a_bits_address;
    request.mask = dut_->slave_port_0_0_a_bits_mask;
    request.corrupt = dut_->slave_port_0_0_a_bits_corrupt;
    for (size_t index = 0; index < request.data.size(); ++index) {
      request.data[index] = dut_->slave_port_0_0_a_bits_data[index];
    }
  }
  memory_.observe(request, dut_->slave_port_0_0_d_ready != 0);
}

}  // namespace cute::verification
