// Standalone self-test for ChiSnCore (no DUT, no GoogleTest dependency).
//
// Drives the model through the same per-cycle observe/drive/tick sequence the
// Verilator binding will use, covering:
//   1. ReadNoSnp   -> two CompData beats (dataID 0 then 1), bytes intact
//   2. WriteNoSnpFull -> DBIDResp -> data beats keyed by dbID -> Comp, memory
//      updated, DBID pool recycled
//   3. WriteNoSnpPtl  -> only be-enabled bytes land
//   4. merged CompDBIDResp variant
//   5. protocol checker: DAT with unknown txnID raises error()
//   6. read/write interleaved with independent txnIDs (out-of-order keys)
//   7. protocol checker: txnID reuse while a read is outstanding
//   8. TxnID reuse after the DBID grant is legal (CHI frees the TxnID there)
//   9. DBID pool exhaustion defers the grant instead of failing the case

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "cute_verification/chi_sn_core.h"

namespace {

int failures = 0;

void expect(bool condition, const std::string& what) {
  if (!condition) {
    std::printf("FAIL: %s\n", what.c_str());
    ++failures;
  } else {
    std::printf("ok:   %s\n", what.c_str());
  }
}

using cute::verification::ChiDat;
using cute::verification::ChiReq;
using cute::verification::ChiRsp;
using cute::verification::ChiSnCore;
using cute::verification::kChiComp;
using cute::verification::kChiCompData;
using cute::verification::kChiCompDbidResp;
using cute::verification::kChiDbidResp;
using cute::verification::kChiReadNoSnp;
using cute::verification::kChiWriteNoSnpFull;
using cute::verification::kChiWriteNoSnpPtl;

// Runs cycles until `done` returns true or `limit` cycles pass. Each cycle
// consumes whatever the model presents (one RSP, one DAT), like a DUT with
// permanent ready would.
template <typename Pred>
void run_cycles(ChiSnCore& sn, Pred done, uint64_t limit = 200) {
  for (uint64_t i = 0; i < limit && !done(); ++i) {
    if (sn.rsp_out_valid()) sn.rsp_out_consume();
    if (sn.dat_out_valid()) sn.dat_out_consume();
    sn.tick();
  }
}

std::vector<uint8_t> ramp(uint8_t begin, size_t count) {
  std::vector<uint8_t> bytes;
  for (size_t i = 0; i < count; ++i) bytes.push_back(begin + static_cast<uint8_t>(i));
  return bytes;
}

// The check field TXDAT is expected to produce: odd parity per byte.
uint32_t odd_parity_of(const ChiDat& dat) {
  uint32_t check = 0;
  for (size_t i = 0; i < cute::verification::kChiDataBytes; ++i) {
    if ((__builtin_popcount(dat.data[i]) & 1) == 0) check |= 1u << i;
  }
  return check;
}

}  // namespace

int main() {
  // ---- 1. ReadNoSnp returns both beats with the prefilled bytes ----
  {
    ChiSnCore sn(/*response_latency=*/4);
    sn.load(0x1000, ramp(0x10, 64));
    ChiReq req{kChiReadNoSnp, /*txn_id=*/5, /*size=*/6, /*addr=*/0x1000};
    sn.on_req_fire(req);

    ChiDat beats[2] = {};
    bool got_comp = false;
    run_cycles(sn, [&] {
      if (sn.dat_out_valid()) {
        const uint32_t idx = sn.dat_out().data_id;
        if (idx < 2) beats[idx] = sn.dat_out();
        sn.dat_out_consume();
      }
      if (sn.rsp_out_valid()) {
        got_comp = got_comp || sn.rsp_out().opcode == kChiCompData;
        sn.rsp_out_consume();
      }
      return beats[0].txn_id != 0 && beats[1].txn_id != 0;
    });

    expect(beats[0].opcode == kChiCompData && beats[1].opcode == kChiCompData,
           "read: two CompData beats");
    expect(beats[0].txn_id == 5 && beats[1].txn_id == 5, "read: txnID echoed");
    bool bytes_ok = true;
    for (size_t i = 0; i < 32; ++i) {
      bytes_ok = bytes_ok && beats[0].data[i] == uint8_t(0x10 + i) &&
                 beats[1].data[i] == uint8_t(0x30 + i);
    }
    expect(bytes_ok, "read: 64B payload matches memory_init");
    expect(sn.error().empty(), "read: no protocol error");
    expect(!sn.dat_out_valid(), "read: no extra beats after the line");
    expect(sn.dat_consumed_count() == 2,
           "read: two CompData consumes counted");
  }

  // ---- 2. WriteNoSnpFull: DBIDResp -> data(dbID) -> Comp, memory updated ----
  {
    ChiSnCore sn(4);
    ChiReq req{kChiWriteNoSnpFull, /*txn_id=*/9, 6, /*addr=*/0x2000};
    sn.on_req_fire(req);

    uint32_t db_id = 0xFFFFFFFFu;
    bool got_dbid = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        db_id = sn.rsp_out().db_id;
        got_dbid = true;
        sn.rsp_out_consume();
      }
      return got_dbid;
    });
    expect(got_dbid && sn.rsp_out().txn_id != 0, "write: DBIDResp issued");
    expect(sn.rsp_out().txn_id == 9, "write: DBIDResp echoes req txnID");

    ChiDat beat{};
    beat.txn_id = db_id;  // DUT carries the granted dbID after the grant
    for (uint32_t half = 0; half < 2; ++half) {
      beat.data_id = half;
      beat.be = 0xFFFFFFFFu;
      beat.data = {{}};
      for (size_t i = 0; i < 32; ++i) beat.data[i] = uint8_t(0xA0 + half * 32 + i);
      beat.data_check = odd_parity_of(beat);
      sn.on_dat_fire(beat);
    }

    bool got_comp = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid()) {
        got_comp = got_comp || sn.rsp_out().opcode == kChiComp;
        sn.rsp_out_consume();
      }
      return got_comp;
    });
    expect(got_comp, "write: Comp after all beats");

    const std::vector<uint8_t> back = sn.read(0x2000, 64);
    bool stored = true;
    for (size_t i = 0; i < 64; ++i) stored = stored && back[i] == uint8_t(0xA0 + i);
    expect(stored, "write: 64B landed in memory");

    // DBID recycling: a second write must be granted some dbID again.
    ChiReq req2{kChiWriteNoSnpFull, 10, 6, 0x2100};
    sn.on_req_fire(req2);
    bool got_dbid2 = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        got_dbid2 = true;
        sn.rsp_out_consume();
      }
      return got_dbid2;
    });
    expect(got_dbid2, "write: DBID pool recycled for the next write");
    expect(sn.error().empty(), "write: no protocol error");
    expect(sn.dat_tx_fire_count() == 2, "write: two DAT fires counted");
  }

  // ---- 3. WriteNoSnpPtl honours the byte enables ----
  {
    ChiSnCore sn(2);
    sn.load(0x3000, std::vector<uint8_t>(64, 0xEE));
    ChiReq req{kChiWriteNoSnpPtl, 3, 6, 0x3000};
    sn.on_req_fire(req);
    uint32_t db_id = 0;
    bool got_dbid = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        db_id = sn.rsp_out().db_id;
        got_dbid = true;
        sn.rsp_out_consume();
      }
      return got_dbid;
    });
    ChiDat beat{};
    beat.txn_id = db_id;
    beat.data_id = 0;
    beat.be = 0x0000FFFFu;  // only the first 16 bytes of beat 0
    for (size_t i = 0; i < 32; ++i) beat.data[i] = 0x11;
    beat.data_check = odd_parity_of(beat);
    sn.on_dat_fire(beat);
    // Second beat with no enables must still count toward completion.
    ChiDat beat1 = beat;
    beat1.data_id = 1;
    beat1.be = 0;
    sn.on_dat_fire(beat1);

    bool got_comp = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid()) {
        got_comp = got_comp || sn.rsp_out().opcode == kChiComp;
        sn.rsp_out_consume();
      }
      return got_comp;
    });
    const std::vector<uint8_t> back = sn.read(0x3000, 64);
    bool mask_ok = true;
    for (size_t i = 0; i < 64; ++i) {
      const uint8_t want = (i < 16) ? 0x11 : 0xEE;
      mask_ok = mask_ok && back[i] == want;
    }
    expect(mask_ok, "partial write: only be-enabled bytes changed");
  }

  // ---- 4. Merged CompDBIDResp variant ----
  {
    ChiSnCore sn(2);
    sn.set_compdbid_merged(true);
    ChiReq req{kChiWriteNoSnpFull, 7, 6, 0x4000};
    sn.on_req_fire(req);
    bool got_merged = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid()) {
        got_merged = sn.rsp_out().opcode == kChiCompDbidResp;
        sn.rsp_out_consume();
      }
      return got_merged;
    });
    expect(got_merged, "merged: single CompDBIDResp (no separate Comp)");
  }

  // ---- 4b. MakeUnique (permission class) gets a bare Comp, no DBID ----
  {
    ChiSnCore sn(2);
    sn.on_req_fire(ChiReq{cute::verification::kChiMakeUnique,
                          /*txn_id=*/21, /*size=*/6, /*addr=*/0x4800});
    bool got_comp = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid()) {
        got_comp = sn.rsp_out().opcode == kChiComp &&
                   sn.rsp_out().txn_id == 21;
        sn.rsp_out_consume();
      }
      return got_comp;
    });
    expect(got_comp, "grant: MakeUnique answered with bare Comp");
    expect(sn.error().empty(), "grant: no protocol error");
  }

  // ---- 4c. WriteBackFull defaults to merged CompDBIDResp; data beats
  //          arriving after the merged grant still land ----
  {
    ChiSnCore sn(2);
    sn.on_req_fire(ChiReq{cute::verification::kChiWriteBackFull,
                          /*txn_id=*/31, 6, /*addr=*/0x4900});
    uint32_t db_id = 0xFFFFFFFFu;
    bool got_merged = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid()) {
        got_merged = sn.rsp_out().opcode == kChiCompDbidResp;
        db_id = sn.rsp_out().db_id;
        sn.rsp_out_consume();
      }
      return got_merged;
    });
    expect(got_merged, "writeback: merged CompDBIDResp by default");
    ChiDat beat{};
    beat.txn_id = db_id;
    beat.data_id = 0;
    beat.be = 0xFFFFFFFFu;
    for (size_t i = 0; i < 32; ++i) beat.data[i] = 0x5A;
    beat.data_check = odd_parity_of(beat);
    sn.on_dat_fire(beat);
    ChiDat beat1 = beat;
    beat1.data_id = 1;
    sn.on_dat_fire(beat1);
    const std::vector<uint8_t> back = sn.read(0x4900, 64);
    bool stored = true;
    for (size_t i = 0; i < 64; ++i) stored = stored && back[i] == 0x5A;
    expect(stored, "writeback: data after merged grant lands in memory");
    expect(sn.error().empty(), "writeback: no unknown-txnID false positive");
  }

  // ---- 5. Checker: unknown txnID on DAT is reported ----
  {
    ChiSnCore sn(2);
    ChiDat bogus{};
    bogus.txn_id = 63;  // never granted
    bogus.data_id = 0;
    bogus.be = 0xFFFFFFFFu;
    sn.on_dat_fire(bogus);
    expect(!sn.error().empty(), "checker: unknown txnID DAT raises error");
  }

  // ---- 6. Interleaved independent transactions ----
  {
    ChiSnCore sn(3);
    sn.load(0x5000, ramp(0x00, 64));
    sn.load(0x6000, ramp(0x40, 64));
    sn.on_req_fire(ChiReq{kChiReadNoSnp, 100, 6, 0x5000});
    sn.on_req_fire(ChiReq{kChiReadNoSnp, 200, 6, 0x6000});

    ChiDat beats[2][2] = {};
    run_cycles(sn, [&] {
      if (sn.dat_out_valid()) {
        const ChiDat d = sn.dat_out();
        if (d.txn_id == 100 && d.data_id < 2) beats[0][d.data_id] = d;
        if (d.txn_id == 200 && d.data_id < 2) beats[1][d.data_id] = d;
        sn.dat_out_consume();
      }
      return beats[0][1].txn_id != 0 && beats[1][1].txn_id != 0;
    });
    bool both_ok = beats[0][0].data[0] == 0x00 && beats[1][0].data[0] == 0x40;
    expect(both_ok, "interleave: both reads returned their own data");
    expect(sn.error().empty(), "interleave: no protocol error");
  }

  // ---- 7. Checker: txnID reuse while outstanding is reported ----
  {
    ChiSnCore sn(50);  // long latency so the first read stays outstanding
    sn.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/77, 6, 0x7000});
    expect(sn.error().empty(), "txnID reuse: first read accepted");
    sn.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/77, 6, 0x7100});
    expect(sn.error().find("reused") != std::string::npos,
           "txnID reuse: duplicate reported");
  }

  // ---- 8. TxnID reuse after the DBID grant is legal (CHI frees the TxnID
  //          at DBIDResp; beats and Comp stay keyed by the DBID) ----
  {
    ChiSnCore sn(4);
    sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, /*txn_id=*/81, 6, 0x7200});
    bool got_dbid = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        got_dbid = true;
        sn.rsp_out_consume();
      }
      return got_dbid;
    });
    expect(got_dbid, "grant-reuse: DBIDResp delivered");
    // The write still owes both data beats, yet the requester may already
    // reuse the TxnID.
    sn.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/81, 6, 0x7000});
    expect(sn.error().empty(), "grant-reuse: TxnID reusable after grant");
  }

  // ---- 9. DBID pool exhaustion defers the grant instead of failing ----
  {
    ChiSnCore sn(4);
    // kDbidPoolSize (8) writes hold every DBID; no beats, so none recycles.
    std::vector<uint32_t> db_ids;
    for (uint32_t i = 0; i < 8; ++i) {
      sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, /*txn_id=*/300 + i, 6,
                            /*addr=*/0x8000 + i * 0x40});
    }
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        db_ids.push_back(sn.rsp_out().db_id);
        sn.rsp_out_consume();
      }
      return db_ids.size() == 8;
    });
    expect(db_ids.size() == 8, "pool: burst granted 8 DBIDs");
    expect(sn.error().empty(), "pool: 8 concurrent writes accepted");

    // The 9th write finds no DBID: the grant must defer, not fail.
    sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, /*txn_id=*/400, 6, 0x9000});
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid()) sn.rsp_out_consume();
      return false;  // only advance cycles; nothing should be presented
    }, 8);
    expect(sn.error().empty(), "pool: exhausted pool defers instead of fail");

    // Completing write #0 recycles its DBID; the deferred grant appears.
    ChiDat beat{};
    beat.txn_id = db_ids[0];
    beat.be = 0xFFFFFFFFu;
    beat.data = {{}};
    for (size_t i = 0; i < 32; ++i) beat.data[i] = uint8_t(0xC0 + i);
    beat.data_check = odd_parity_of(beat);
    beat.data_id = 0;
    sn.on_dat_fire(beat);
    beat.data_id = 1;
    for (size_t i = 0; i < 32; ++i) beat.data[i] = uint8_t(0xE0 + i);
    beat.data_check = odd_parity_of(beat);
    sn.on_dat_fire(beat);
    bool deferred_granted = false;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid()) {
        deferred_granted = deferred_granted ||
                           (sn.rsp_out().opcode == kChiDbidResp &&
                            sn.rsp_out().txn_id == 400);
        sn.rsp_out_consume();
      }
      return deferred_granted;
    });
    expect(deferred_granted, "pool: deferred write granted after a recycle");
    expect(sn.error().empty(), "pool: deferral ran clean");
  }

  // ---- 8. Checker: duplicate DAT beat is reported ----
  {
    ChiSnCore sn(2);
    sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, 11, 6, 0x7200});
    uint32_t db_id = 0;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        db_id = sn.rsp_out().db_id;
        sn.rsp_out_consume();
        return true;
      }
      return false;
    });
    ChiDat beat{};
    beat.txn_id = db_id;
    beat.data_id = 0;
    beat.be = 0xFFFFFFFFu;
    for (size_t i = 0; i < 32; ++i) beat.data[i] = uint8_t(0xC0 + i);
    beat.data_check = odd_parity_of(beat);
    sn.on_dat_fire(beat);
    sn.on_dat_fire(beat);  // same dataID again
    expect(sn.error().find("duplicate DAT dataID") != std::string::npos,
           "dup beat: duplicate dataID reported");
  }

  // ---- 8b. Checker: out-of-order DAT beats are reported ----
  {
    ChiSnCore sn(2);
    sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, 12, 6, 0x7300});
    uint32_t db_id = 0;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        db_id = sn.rsp_out().db_id;
        sn.rsp_out_consume();
        return true;
      }
      return false;
    });
    ChiDat beat{};
    beat.txn_id = db_id;
    beat.be = 0xFFFFFFFFu;
    for (size_t i = 0; i < 32; ++i) beat.data[i] = uint8_t(0xD0 + i);
    beat.data_check = odd_parity_of(beat);
    beat.data_id = 1;   // second half first ...
    sn.on_dat_fire(beat);
    expect(sn.error().empty(), "order: high dataID alone still legal");
    beat.data_id = 0;   // ... then the first half is out of order
    sn.on_dat_fire(beat);
    expect(sn.error().find("out of order") != std::string::npos,
           "order: descending dataID reported");
  }

  // ---- 9. Checker: wrong dataCheck parity is reported ----
  {
    ChiSnCore sn(2);
    sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, 13, 6, 0x7400});
    uint32_t db_id = 0;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        db_id = sn.rsp_out().db_id;
        sn.rsp_out_consume();
        return true;
      }
      return false;
    });
    ChiDat beat{};
    beat.txn_id = db_id;
    beat.data_id = 0;
    beat.be = 0xFFFFFFFFu;
    for (size_t i = 0; i < 32; ++i) beat.data[i] = uint8_t(0xE0 + i);
    beat.data_check = odd_parity_of(beat) ^ 0x1u;  // corrupt byte 0's bit
    sn.on_dat_fire(beat);
    expect(sn.error().find("dataCheck parity wrong") != std::string::npos,
           "parity: corrupted check bit reported");
  }

  // ---- 10. Checker: CompAck must match a delivered CompData line ----
  {
    ChiSnCore sn(2);
    sn.on_rsp_fire(ChiRsp{cute::verification::kChiCompAck, /*txn_id=*/55, 0});
    expect(sn.error().find("CompAck") != std::string::npos,
           "compack: unknown txn reported");

    ChiSnCore sn2(2);
    sn2.load(0x7500, ramp(0x20, 64));
    sn2.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/56, 6, 0x7500});
    run_cycles(sn2, [&] { return false; }, 20);  // let the line deliver
    sn2.on_rsp_fire(ChiRsp{cute::verification::kChiCompAck, /*txn_id=*/56, 0});
    expect(sn2.error().empty(), "compack: ack after delivered line accepted");
    sn2.on_rsp_fire(ChiRsp{cute::verification::kChiCompAck, /*txn_id=*/56, 0});
    expect(sn2.error().find("CompAck") != std::string::npos,
           "compack: double ack reported");

    // The L2 hardwires CompAck txnID=0: those are volume-bounded instead of
    // key-matched, so any count up to the delivered lines stays legal.
    // (Fresh instance: error() is sticky after the double-ack above.)
    ChiSnCore sn3(2);
    sn3.load(0x7800, ramp(0x60, 64));
    sn3.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/57, 6, 0x7800});
    sn3.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/58, 6, 0x7840});
    run_cycles(sn3, [&] { return false; }, 20);  // deliver both lines
    sn3.on_rsp_fire(ChiRsp{cute::verification::kChiCompAck, 0, 0});
    sn3.on_rsp_fire(ChiRsp{cute::verification::kChiCompAck, 0, 0});
    expect(sn3.error().empty(), "compack: two lines, two zero-keyed acks");
    sn3.on_rsp_fire(ChiRsp{cute::verification::kChiCompAck, 0, 0});
    expect(sn3.error().find("exceed") != std::string::npos,
           "compack: zero-keyed ack past volume reported");

    // CompAck also answers permission grants' Comp (MakeUnique & co).
    ChiSnCore sn4(2);
    sn4.on_req_fire(ChiReq{cute::verification::kChiMakeUnique,
                           /*txn_id=*/81, 6, 0x7900});
    run_cycles(sn4, [&] { return false; }, 20);
    sn4.on_rsp_fire(ChiRsp{cute::verification::kChiCompAck, 0, 0});
    expect(sn4.error().empty(), "compack: grant Comp acked within volume");
  }

  // ---- 11. Watchdog summary names the stuck transactions ----
  {
    ChiSnCore sn(50);  // long latency keeps both jobs outstanding
    const std::string idle = sn.outstanding_summary();
    expect(idle.find("0 read(s), 0 write(s), 0 grant(s)") != std::string::npos,
           "summary: idle model reports zero outstanding");
    sn.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/91, 6, 0x7600});
    sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, /*txn_id=*/92, 6, 0x7700});
    run_cycles(sn, [&] { return false; }, 40);  // writes need beats, read long done?
    const std::string busy = sn.outstanding_summary();
    expect(busy.find("read txn 91") != std::string::npos ||
               busy.find("write txn 92") != std::string::npos,
           "summary: outstanding transactions listed");
    expect(busy.find("waiting") != std::string::npos,
           "summary: wait states named");
  }

  // ---- 12. Watchdog milestone counters (see watchdog.h): request-side churn
  //          is not a milestone, completions count once, and consuming with
  //          nothing valid must not count ----
  {
    ChiSnCore sn(2);
    expect(sn.milestone_stamp() == 0, "watchdog: fresh model stamps zero");

    sn.load(0x8000, ramp(0x00, 64));
    sn.on_req_fire(ChiReq{kChiReadNoSnp, /*txn_id=*/95, 6, 0x8000});
    expect(sn.milestone_stamp() == 0,
           "watchdog: tx_req fire is not a milestone");

    // Key the drain on the consume counter, not on idle outputs: with a
    // nonzero response latency both outputs are idle at cycle 0 and an
    // idleness predicate would exit before anything is delivered.
    run_cycles(sn, [&] { return sn.dat_consumed_count() == 2; }, 100);
    run_cycles(sn, [&] { return false; }, 20);  // drain any trailing RSP
    const uint64_t after_read = sn.milestone_stamp();
    expect(sn.dat_consumed_count() == 2,
           "watchdog: read line delivered as two counted DAT consumes");
    expect(sn.rsp_consumed_count() == 0,
           "watchdog: ReadNoSnp delivers data only (no RSP)");
    expect(after_read == 2, "watchdog: read stamp = the two consumes");
    expect(sn.dat_tx_fire_count() == 0,
           "watchdog: no write beats on a read");

    sn.on_req_fire(ChiReq{kChiWriteNoSnpFull, /*txn_id=*/96, 6, 0x8100});
    expect(sn.milestone_stamp() == after_read,
           "watchdog: write request alone is not a milestone");
    uint32_t db_id = 0;
    run_cycles(sn, [&] {
      if (sn.rsp_out_valid() && sn.rsp_out().opcode == kChiDbidResp) {
        db_id = sn.rsp_out().db_id;
        sn.rsp_out_consume();
        return true;
      }
      return false;
    });
    expect(sn.milestone_stamp() > after_read,
           "watchdog: DBIDResp consume counted");

    ChiDat beat{};
    beat.txn_id = db_id;
    beat.be = 0xFFFFFFFFu;
    beat.data_check = 0;
    for (size_t i = 0; i < 32; ++i) beat.data[i] = uint8_t(0xF0 + i);
    beat.data_check = odd_parity_of(beat);
    const uint64_t before_beats = sn.milestone_stamp();
    beat.data_id = 0;
    sn.on_dat_fire(beat);
    beat.data_id = 1;
    sn.on_dat_fire(beat);
    expect(sn.dat_tx_fire_count() == 2,
           "watchdog: each accepted write beat counted once");
    expect(sn.milestone_stamp() > before_beats,
           "watchdog: write beats advance the stamp");

    run_cycles(sn, [&] { return false; }, 50);  // drain the Comp
    const uint64_t drained = sn.milestone_stamp();
    expect(drained > sn.dat_tx_fire_count() + sn.dat_consumed_count(),
           "watchdog: DBIDResp and Comp consumes included in stamp");

    // Consume calls with nothing valid must not move the stamp.
    sn.rsp_out_consume();
    sn.dat_out_consume();
    expect(sn.milestone_stamp() == drained,
           "watchdog: double consume does not double count");
    expect(sn.error().empty(), "watchdog: scenario ran clean");
  }

  if (failures == 0) {
    std::printf("chi_sn_selftest: ALL PASSED\n");
    return 0;
  }
  std::printf("chi_sn_selftest: %d FAILURE(S)\n", failures);
  return 1;
}
