#include "cute_verification/chi_sn_model.h"

#if CUTE_TEST_WITH_L2

#include <array>
#include <cstdio>
#include <cstdlib>

#include CUTE_MODEL_HEADER

#include "cute_verification/scoreboard.h"

namespace cute::verification {

namespace {

// One fired A-channel write beat is 32 bytes (256-bit post-width-conversion
// data, 32-bit mask); byte lane i covers beatAddress + i when mask(i) is set.
// Same shape as the VCS DPI cute_vcs_l2_observe_write path.
template <typename DataWords>
void feed_write_observer(Scoreboard* observer, uint64_t address,
                         uint32_t mask_bits, const DataWords& data) {
  std::array<uint8_t, 32> bytes{};
  std::array<uint8_t, 32> byte_mask{};
  for (size_t word = 0; word < 8; ++word) {
    const uint32_t packed = static_cast<uint32_t>(data[word]);
    for (size_t byte = 0; byte < 4; ++byte) {
      const size_t index = word * 4 + byte;
      bytes[index] = static_cast<uint8_t>(packed >> (byte * 8));
      byte_mask[index] = static_cast<uint8_t>((mask_bits >> index) & 1u);
    }
  }
  observer->observe_memory_write(address, bytes.data(), byte_mask.data(),
                                 bytes.size());
}

}  // namespace

ChiSnModel::ChiSnModel(CUTE_MODEL_CLASS* dut)
    : dut_(dut), core_(/*response_latency=*/8) {}

void ChiSnModel::set_write_observer(Scoreboard* observer) {
  write_observer_ = observer;
}

void ChiSnModel::load(uint64_t address, const std::vector<uint8_t>& bytes) {
  core_.load(address, bytes);
}

std::vector<uint8_t> ChiSnModel::read(uint64_t address, size_t size) const {
  return core_.read(address, size);
}

void ChiSnModel::set_response_latency(uint64_t cycles) {
  core_.set_response_latency(cycles);
}

void ChiSnModel::set_response_source_delay(uint64_t) {}

void ChiSnModel::set_matrix_read_responses(bool) {}

void ChiSnModel::drive_inputs() {
  // The SN never backpressures the DUT in this model.
  dut_->io_chi_tx_req_ready = 1;
  dut_->io_chi_tx_rsp_ready = 1;
  dut_->io_chi_tx_dat_ready = 1;

  // rx_rsp: DBIDResp / CompDBIDResp / Comp grants and completions.
  const bool rsp_valid = core_.rsp_out_valid();
  dut_->io_chi_rx_rsp_valid = rsp_valid;
  if (rsp_valid) {
    const ChiRsp& rsp = core_.rsp_out();
    dut_->io_chi_rx_rsp_bits_opcode = rsp.opcode;
    dut_->io_chi_rx_rsp_bits_txnID = rsp.txn_id;
    dut_->io_chi_rx_rsp_bits_dbID = rsp.db_id;
    dut_->io_chi_rx_rsp_bits_respErr = 0;
    dut_->io_chi_rx_rsp_bits_resp = 0;
    static const bool dbg = (std::getenv("CUTE_DEBUG_SEQ") != nullptr);
    static uint64_t dbg_rsps = 0;
    if (dbg) {
      std::fprintf(stderr, "[chi-rx] rsp#%llu op=0x%x txn=%u dbid=%u\n",
                   static_cast<unsigned long long>(dbg_rsps++), rsp.opcode,
                   rsp.txn_id, rsp.db_id);
    }
  }

  // rx_dat: CompData beats (256-bit data flits, 8 byte words).
  const bool dat_valid = core_.dat_out_valid();
  dut_->io_chi_rx_dat_valid = dat_valid;
  if (dat_valid) {
    const ChiDat& dat = core_.dat_out();
    dut_->io_chi_rx_dat_bits_opcode = dat.opcode;
    dut_->io_chi_rx_dat_bits_txnID = dat.txn_id;
    // On-the-wire dataID counts 32B halves in 64B units per the L2 RXDAT
    // (first=0, last=2); the model's internal index stays 0/1.
    dut_->io_chi_rx_dat_bits_dataID = dat.data_id * 2;
    dut_->io_chi_rx_dat_bits_dataSource = 0;
    dut_->io_chi_rx_dat_bits_respErr = 0;
    dut_->io_chi_rx_dat_bits_resp = 0;
    // The 256-bit data port is 8 x 32-bit words (little-endian bytes within
    // each word), not raw bytes.
    for (size_t word = 0; word < 8; ++word) {
      uint32_t packed = 0;
      for (size_t b = 0; b < 4; ++b) {
        packed |= static_cast<uint32_t>(dat.data[word * 4 + b]) << (8 * b);
      }
      dut_->io_chi_rx_dat_bits_data[word] = packed;
    }
    // L2Param dataCheck = "oddparity" (coupledL2/RXDAT case 1): check bit i
    // complements byte i's XOR reduction so data+check has odd weight.
    uint32_t data_check = 0;
    for (size_t i = 0; i < kChiDataBytes; ++i) {
      const uint8_t byte = dat.data[i];
      const int ones = __builtin_popcount(byte);
      if ((ones & 1) == 0) data_check |= 1u << i;
    }
    dut_->io_chi_rx_dat_bits_dataCheck = data_check;
    static const bool dbg = (std::getenv("CUTE_DEBUG_SEQ") != nullptr);
    static uint64_t dbg_flits = 0;
    if (dbg) {
      std::fprintf(stderr,
                   "[chi-dbg] flit %llu dataID=%u d0=0x%02x d1=0x%02x "
                   "d2=0x%02x check=0x%08x\n",
                   static_cast<unsigned long long>(dbg_flits++),
                   dat.data_id * 2, dat.data[0], dat.data[1], dat.data[2],
                   data_check);
    }
  }

  // NoSnoop configuration: the SN never raises a snoop.
  dut_->io_chi_rx_snp_valid = 0;
}

void ChiSnModel::observe_handshakes() {
  static const bool dbg = (std::getenv("CUTE_DEBUG_SEQ") != nullptr);
  static uint64_t dbg_reqs = 0;
  if (dut_->io_chi_tx_req_valid && dut_->io_chi_tx_req_ready) {
    ChiReq req;
    req.opcode = dut_->io_chi_tx_req_bits_opcode;
    req.txn_id = dut_->io_chi_tx_req_bits_txnID;
    req.size = dut_->io_chi_tx_req_bits_size;
    req.addr = dut_->io_chi_tx_req_bits_addr;
    if (dbg) {
      std::fprintf(stderr, "[chi-tx] req#%llu op=0x%x txn=%u sz=%u addr=0x%llx\n",
                   static_cast<unsigned long long>(dbg_reqs++), req.opcode,
                   req.txn_id, req.size,
                   static_cast<unsigned long long>(req.addr));
    }
    core_.on_req_fire(req);
  }
  if (dut_->io_chi_tx_dat_valid && dut_->io_chi_tx_dat_ready) {
    ChiDat dat;
    if (dbg) {
      std::fprintf(stderr, "[chi-tx] dat txn=%u dataID=%u\n",
                   static_cast<uint32_t>(dut_->io_chi_tx_dat_bits_txnID),
                   static_cast<uint32_t>(dut_->io_chi_tx_dat_bits_dataID));
    }
    dat.opcode = dut_->io_chi_tx_dat_bits_opcode;
    dat.txn_id = dut_->io_chi_tx_dat_bits_txnID;
    dat.data_id = dut_->io_chi_tx_dat_bits_dataID / 2;
    dat.be = dut_->io_chi_tx_dat_bits_be;
    dat.data_check = dut_->io_chi_tx_dat_bits_dataCheck;
    for (size_t word = 0; word < 8; ++word) {
      const uint32_t packed = dut_->io_chi_tx_dat_bits_data[word];
      for (size_t b = 0; b < 4; ++b) {
        dat.data[word * 4 + b] = static_cast<uint8_t>(packed >> (8 * b));
      }
    }
    core_.on_dat_fire(dat);
  }
  if (dut_->io_chi_tx_rsp_valid && dut_->io_chi_tx_rsp_ready) {
    ChiRsp rsp;
    rsp.opcode = dut_->io_chi_tx_rsp_bits_opcode;
    rsp.txn_id = dut_->io_chi_tx_rsp_bits_txnID;
    core_.on_rsp_fire(rsp);
  }
  if (dut_->io_chi_rx_rsp_valid && dut_->io_chi_rx_rsp_ready) {
    core_.rsp_out_consume();
  }
  if (dut_->io_chi_rx_dat_valid && dut_->io_chi_rx_dat_ready) {
    core_.dat_out_consume();
  }
  // CUTE->L2 boundary write beats (io.l2Write probe, one Vec entry per CUTE
  // bank). Verilator flattens the Vec into per-bank port names, hence the
  // macro unrolling; sampling fire && isWrite mirrors the probe contract.
  if (write_observer_ != nullptr) {
#define CUTE_L2W_BEAT(bank)                                              \
  if (dut_->io_l2Write_##bank##_fire && dut_->io_l2Write_##bank##_isWrite) { \
    feed_write_observer(write_observer_, dut_->io_l2Write_##bank##_beatAddress, \
                        dut_->io_l2Write_##bank##_mask,                   \
                        dut_->io_l2Write_##bank##_data);                  \
  }
    CUTE_L2W_BEAT(0)
    CUTE_L2W_BEAT(1)
    CUTE_L2W_BEAT(2)
    CUTE_L2W_BEAT(3)
    CUTE_L2W_BEAT(4)
    CUTE_L2W_BEAT(5)
    CUTE_L2W_BEAT(6)
    CUTE_L2W_BEAT(7)
#undef CUTE_L2W_BEAT
  }
  core_.tick();
}

}  // namespace cute::verification

#endif  // CUTE_TEST_WITH_L2
