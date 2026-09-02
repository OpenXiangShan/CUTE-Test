#include "cute_verification/chi_sn_core.h"

#include <algorithm>
#include <sstream>

namespace cute::verification {

namespace {

constexpr uint64_t kDbidPoolSize = 8;

uint64_t line_base(uint64_t address) { return address & ~(kChiLineBytes - 1); }

bool is_read_opcode(uint32_t opcode) {
  switch (opcode) {
    case kChiReadShared:
    case kChiReadClean:
    case kChiReadOnce:
    case kChiReadNoSnp:
    case kChiReadUnique:
    case kChiReadNotSharedDirty:
      return true;
    default:
      return false;
  }
}

bool is_write_opcode(uint32_t opcode) {
  switch (opcode) {
    case kChiWriteEvictFull:
    case kChiWriteCleanFull:
    case kChiWriteUniquePtl:
    case kChiWriteUniqueFull:
    case kChiWriteBackPtl:
    case kChiWriteBackFull:
    case kChiWriteNoSnpPtl:
    case kChiWriteNoSnpFull:
      return true;
    default:
      return false;
  }
}

}  // namespace

ChiSnCore::ChiSnCore(uint64_t response_latency)
    : response_latency_(response_latency) {
  for (uint32_t id = 0; id < kDbidPoolSize; ++id) free_dbids_.push_back(id);
}

void ChiSnCore::load(uint64_t address, const std::vector<uint8_t>& bytes) {
  for (size_t i = 0; i < bytes.size(); ++i) {
    const uint64_t addr = address + i;
    auto& line = memory_[line_base(addr)];
    line[addr % kChiLineBytes] = bytes[i];
  }
}

std::vector<uint8_t> ChiSnCore::read(uint64_t address, size_t size) const {
  std::vector<uint8_t> bytes(size, 0);
  for (size_t i = 0; i < size; ++i) {
    const uint64_t addr = address + i;
    const auto it = memory_.find(line_base(addr));
    if (it != memory_.end()) bytes[i] = it->second[addr % kChiLineBytes];
  }
  return bytes;
}

void ChiSnCore::on_req_fire(const ChiReq& req) {
  if (req.size > 6) {
    std::ostringstream message;
    message << "CHI SN: unsupported size " << req.size
            << " (only up to 64B lines are modelled)";
    fail(message.str());
    return;
  }
  const uint32_t bytes = 1u << req.size;
  if (is_read_opcode(req.opcode)) {
    PendingRead job;
    job.txn_id = req.txn_id;
    job.addr = req.addr;
    job.total_beats = bytes / kChiDataBytes;
    job.beats_left = job.total_beats;
    job.ready_cycle = cycle_ + response_latency_;
    const std::vector<uint8_t> line = read(req.addr, bytes);
    std::copy(line.begin(), line.end(), job.line.begin());
    reads_.push_back(job);
    ++accepted_reads_;
    return;
  }
  if (is_write_opcode(req.opcode)) {
    uint32_t db_id = 0;
    if (!allocate_dbid(&db_id)) {
      fail("CHI SN: DBID pool exhausted");
      return;
    }
    PendingWrite job;
    job.req_txn_id = req.txn_id;
    job.db_id = db_id;
    job.addr = req.addr;
    job.beats_expected = bytes / kChiDataBytes;
    job.partial = req.opcode == kChiWriteNoSnpPtl ||
                  req.opcode == kChiWriteUniquePtl ||
                  req.opcode == kChiWriteBackPtl;
    job.ready_cycle = cycle_ + response_latency_;
    writes_.push_back(job);
    ++accepted_writes_;
    return;
  }
  std::ostringstream message;
  message << "CHI SN: unexpected REQ opcode 0x" << std::hex << req.opcode;
  fail(message.str());
}

void ChiSnCore::on_dat_fire(const ChiDat& dat) {
  // After the DBIDResp the DUT carries the granted dbID in txnID; match
  // pending writes on that key. Data arriving before the grant is tolerated
  // as long as the dbID matches.
  PendingWrite* job = nullptr;
  for (auto& write : writes_) {
    if (write.db_id == dat.txn_id && !write.comp_sent) {
      job = &write;
      break;
    }
  }
  if (job == nullptr) {
    std::ostringstream message;
    message << "CHI SN: DAT beat with unknown/retired txnID " << dat.txn_id;
    fail(message.str());
    return;
  }
  if (dat.data_id >= 2) {
    std::ostringstream message;
    message << "CHI SN: DAT dataID " << dat.data_id
            << " outside the modelled 64B line";
    fail(message.str());
    return;
  }
  const uint64_t beat_addr = line_base(job->addr) + dat.data_id * kChiDataBytes;
  for (size_t i = 0; i < kChiDataBytes; ++i) {
    if (job->partial && ((dat.be >> i) & 1u) == 0) continue;
    auto& line = memory_[line_base(beat_addr)];
    line[beat_addr % kChiLineBytes + i] = dat.data[i];
  }
  if (++job->beats_received >= job->beats_expected) job->data_complete = true;
}

void ChiSnCore::on_rsp_fire(const ChiRsp& rsp) {
  if (rsp.opcode == kChiCompAck) ++compack_count_;
}

void ChiSnCore::rsp_out_consume() { rsp_out_.valid = false; }

void ChiSnCore::dat_out_consume() { dat_out_.valid = false; }

void ChiSnCore::tick() {
  ++cycle_;
  present_next_flits();
}

bool ChiSnCore::allocate_dbid(uint32_t* db_id) {
  if (free_dbids_.empty()) return false;
  *db_id = free_dbids_.front();
  free_dbids_.erase(free_dbids_.begin());
  return true;
}

void ChiSnCore::release_dbid(uint32_t db_id) { free_dbids_.push_back(db_id); }

void ChiSnCore::present_next_flits() {
  // One RSP and one DAT flit may be presented per cycle. Write-side grants
  // (DBIDResp / CompDBIDResp) and completions (Comp) take the RSP slot;
  // read data takes the DAT slot.
  if (!rsp_out_.valid) {
    for (auto& write : writes_) {
      if (write.comp_sent) continue;
      if (!write.dbid_sent) {
        if (write.ready_cycle > cycle_) continue;
        ChiRsp rsp;
        rsp.txn_id = write.req_txn_id;
        rsp.db_id = write.db_id;
        if (compdbid_merged_) {
          rsp.opcode = kChiCompDbidResp;
          write.comp_sent = true;  // the merged flit is also the completion
        } else {
          rsp.opcode = kChiDbidResp;
        }
        write.dbid_sent = true;
        rsp_out_ = {true, rsp};
        break;
      }
      if (write.data_complete) {
        ChiRsp rsp;
        rsp.txn_id = write.db_id;
        rsp.db_id = write.db_id;
        rsp.opcode = kChiComp;
        write.comp_sent = true;
        rsp_out_ = {true, rsp};
        break;
      }
    }
  }

  // Recycle fully finished writes back into the DBID pool.
  for (auto it = writes_.begin(); it != writes_.end();) {
    if (it->dbid_sent && it->comp_sent) {
      release_dbid(it->db_id);
      it = writes_.erase(it);
    } else {
      ++it;
    }
  }

  if (!dat_out_.valid && !reads_.empty()) {
    PendingRead& job = reads_.front();
    if (job.ready_cycle <= cycle_) {
      const uint32_t beat_index = job.total_beats - job.beats_left;
      ChiDat dat;
      dat.opcode = kChiCompData;
      dat.txn_id = job.txn_id;
      dat.data_id = beat_index;  // beats emitted in dataID order 0,1
      const size_t offset = beat_index * kChiDataBytes;
      std::copy(job.line.begin() + offset,
                job.line.begin() + offset + kChiDataBytes, dat.data.begin());
      dat_out_ = {true, dat};
      if (--job.beats_left == 0) reads_.pop_front();
    }
  }
}

void ChiSnCore::fail(const std::string& message) {
  if (error_.empty()) error_ = message;
}

}  // namespace cute::verification
