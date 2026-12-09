// VCS testbench for the CUTE+CoupledL2+CHI DUT (TestTopWithL2).
//
// Same architecture as vcs_tb.sv (the TestTop testbench): the DPI runner in
// cute_vcs_dpi_l2.cpp owns the sequence logic, the CHI SN functional model
// (ChiSnCore) plays the memory backend, and the shell below only moves port
// values across the DPI boundary every half cycle.
//
// Port declarations are 1:1 with the generated TestTopWithL2 module header so
// the instantiation can use .* (a missing/misnamed signal is an elaboration
// error, not an X-propagation bug). SN-side inputs the model never asserts
// are tied to zero; the fields the model actually drives come from the DPI
// drive call.

`timescale 1ns/1ps

module cute_vcs_tb_l2;

  logic  clock;
  logic  reset;
  logic  io_ctrl2top_reset;
  wire  io_ctrl2top_amuCtrl_ready;
  logic  io_ctrl2top_amuCtrl_valid;
  logic [1:0] io_ctrl2top_amuCtrl_bits_op;
  logic [149:0] io_ctrl2top_amuCtrl_bits_data;
  wire  io_ctrl2top_mrelease_valid;
  wire  io_ctrl2top_mrelease_bits_msyncRd_0;
  wire  io_ctrl2top_mrelease_bits_msyncRd_1;
  wire  io_ctrl2top_mrelease_bits_msyncRd_2;
  wire  io_ctrl2top_mrelease_bits_msyncRd_3;
  wire  io_ctrl2top_mrelease_bits_msyncRd_4;
  wire  io_ctrl2top_mrelease_bits_msyncRd_5;
  wire  io_ctrl2top_mrelease_bits_msyncRd_6;
  wire  io_ctrl2top_mrelease_bits_msyncRd_7;
  wire  io_ctrl2top_mrelease_bits_msyncRd_8;
  wire  io_ctrl2top_mrelease_bits_msyncRd_9;
  wire  io_ctrl2top_mrelease_bits_msyncRd_10;
  wire  io_ctrl2top_mrelease_bits_msyncRd_11;
  wire  io_ctrl2top_mrelease_bits_msyncRd_12;
  wire  io_ctrl2top_mrelease_bits_msyncRd_13;
  wire  io_ctrl2top_mrelease_bits_msyncRd_14;
  wire  io_ctrl2top_mrelease_bits_msyncRd_15;
  wire  io_ctrl2top_mrelease_bits_msyncRd_16;
  wire  io_ctrl2top_mrelease_bits_msyncRd_17;
  wire  io_ctrl2top_mrelease_bits_msyncRd_18;
  wire  io_ctrl2top_mrelease_bits_msyncRd_19;
  wire  io_ctrl2top_mrelease_bits_msyncRd_20;
  wire  io_ctrl2top_mrelease_bits_msyncRd_21;
  wire  io_ctrl2top_mrelease_bits_msyncRd_22;
  wire  io_ctrl2top_mrelease_bits_msyncRd_23;
  wire  io_ctrl2top_mrelease_bits_msyncRd_24;
  wire  io_ctrl2top_mrelease_bits_msyncRd_25;
  wire  io_ctrl2top_mrelease_bits_msyncRd_26;
  wire  io_ctrl2top_mrelease_bits_msyncRd_27;
  wire  io_ctrl2top_mrelease_bits_msyncRd_28;
  wire  io_ctrl2top_mrelease_bits_msyncRd_29;
  wire  io_ctrl2top_mrelease_bits_msyncRd_30;
  wire  io_ctrl2top_mrelease_bits_msyncRd_31;
  wire  io_verification_task_busy;
  logic  io_chi_tx_req_ready;
  wire  io_chi_tx_req_valid;
  wire [3:0] io_chi_tx_req_bits_qos;
  wire [10:0] io_chi_tx_req_bits_tgtID;
  wire [10:0] io_chi_tx_req_bits_srcID;
  wire [11:0] io_chi_tx_req_bits_txnID;
  wire [10:0] io_chi_tx_req_bits_returnNID;
  wire  io_chi_tx_req_bits_stashNIDValid;
  wire [11:0] io_chi_tx_req_bits_returnTxnID;
  wire [6:0] io_chi_tx_req_bits_opcode;
  wire [2:0] io_chi_tx_req_bits_size;
  wire [47:0] io_chi_tx_req_bits_addr;
  wire  io_chi_tx_req_bits_ns;
  wire  io_chi_tx_req_bits_likelyshared;
  wire  io_chi_tx_req_bits_allowRetry;
  wire [1:0] io_chi_tx_req_bits_order;
  wire [3:0] io_chi_tx_req_bits_pCrdType;
  wire  io_chi_tx_req_bits_memAttr_allocate;
  wire  io_chi_tx_req_bits_memAttr_cacheable;
  wire  io_chi_tx_req_bits_memAttr_device;
  wire  io_chi_tx_req_bits_memAttr_ewa;
  wire  io_chi_tx_req_bits_snpAttr;
  wire [7:0] io_chi_tx_req_bits_lpIDWithPadding;
  wire  io_chi_tx_req_bits_snoopMe;
  wire  io_chi_tx_req_bits_expCompAck;
  wire [1:0] io_chi_tx_req_bits_tagOp;
  wire  io_chi_tx_req_bits_traceTag;
  wire  io_chi_tx_req_bits_mpam_perfMonGroup;
  wire [8:0] io_chi_tx_req_bits_mpam_partID;
  wire  io_chi_tx_req_bits_mpam_mpamNS;
  wire [3:0] io_chi_tx_req_bits_rsvdc;
  logic  io_chi_tx_rsp_ready;
  wire  io_chi_tx_rsp_valid;
  wire [3:0] io_chi_tx_rsp_bits_qos;
  wire [10:0] io_chi_tx_rsp_bits_tgtID;
  wire [10:0] io_chi_tx_rsp_bits_srcID;
  wire [11:0] io_chi_tx_rsp_bits_txnID;
  wire [4:0] io_chi_tx_rsp_bits_opcode;
  wire [1:0] io_chi_tx_rsp_bits_respErr;
  wire [2:0] io_chi_tx_rsp_bits_resp;
  wire [2:0] io_chi_tx_rsp_bits_fwdState;
  wire [2:0] io_chi_tx_rsp_bits_cBusy;
  wire [11:0] io_chi_tx_rsp_bits_dbID;
  wire [3:0] io_chi_tx_rsp_bits_pCrdType;
  wire [1:0] io_chi_tx_rsp_bits_tagOp;
  wire  io_chi_tx_rsp_bits_traceTag;
  logic  io_chi_tx_dat_ready;
  wire  io_chi_tx_dat_valid;
  wire [3:0] io_chi_tx_dat_bits_qos;
  wire [10:0] io_chi_tx_dat_bits_tgtID;
  wire [10:0] io_chi_tx_dat_bits_srcID;
  wire [11:0] io_chi_tx_dat_bits_txnID;
  wire [10:0] io_chi_tx_dat_bits_homeNID;
  wire [3:0] io_chi_tx_dat_bits_opcode;
  wire [1:0] io_chi_tx_dat_bits_respErr;
  wire [2:0] io_chi_tx_dat_bits_resp;
  wire [3:0] io_chi_tx_dat_bits_dataSource;
  wire [2:0] io_chi_tx_dat_bits_cBusy;
  wire [11:0] io_chi_tx_dat_bits_dbID;
  wire [1:0] io_chi_tx_dat_bits_ccID;
  wire [1:0] io_chi_tx_dat_bits_dataID;
  wire [1:0] io_chi_tx_dat_bits_tagOp;
  wire [7:0] io_chi_tx_dat_bits_tag;
  wire [1:0] io_chi_tx_dat_bits_tu;
  wire  io_chi_tx_dat_bits_traceTag;
  wire [3:0] io_chi_tx_dat_bits_rsvdc;
  wire [31:0] io_chi_tx_dat_bits_be;
  wire [255:0] io_chi_tx_dat_bits_data;
  wire [31:0] io_chi_tx_dat_bits_dataCheck;
  wire [3:0] io_chi_tx_dat_bits_poison;
  wire  io_chi_rx_rsp_ready;
  logic  io_chi_rx_rsp_valid;
  wire [3:0] io_chi_rx_rsp_bits_qos;
  wire [10:0] io_chi_rx_rsp_bits_tgtID;
  wire [10:0] io_chi_rx_rsp_bits_srcID;
  logic [11:0] io_chi_rx_rsp_bits_txnID;
  logic [4:0] io_chi_rx_rsp_bits_opcode;
  wire [1:0] io_chi_rx_rsp_bits_respErr;
  wire [2:0] io_chi_rx_rsp_bits_resp;
  wire [2:0] io_chi_rx_rsp_bits_fwdState;
  wire [2:0] io_chi_rx_rsp_bits_cBusy;
  logic [11:0] io_chi_rx_rsp_bits_dbID;
  wire [3:0] io_chi_rx_rsp_bits_pCrdType;
  wire [1:0] io_chi_rx_rsp_bits_tagOp;
  wire  io_chi_rx_rsp_bits_traceTag;
  wire  io_chi_rx_dat_ready;
  logic  io_chi_rx_dat_valid;
  wire [3:0] io_chi_rx_dat_bits_qos;
  wire [10:0] io_chi_rx_dat_bits_tgtID;
  wire [10:0] io_chi_rx_dat_bits_srcID;
  logic [11:0] io_chi_rx_dat_bits_txnID;
  wire [10:0] io_chi_rx_dat_bits_homeNID;
  logic [3:0] io_chi_rx_dat_bits_opcode;
  wire [1:0] io_chi_rx_dat_bits_respErr;
  wire [2:0] io_chi_rx_dat_bits_resp;
  logic [3:0] io_chi_rx_dat_bits_dataSource;
  wire [2:0] io_chi_rx_dat_bits_cBusy;
  wire [11:0] io_chi_rx_dat_bits_dbID;
  wire [1:0] io_chi_rx_dat_bits_ccID;
  logic [1:0] io_chi_rx_dat_bits_dataID;
  wire [1:0] io_chi_rx_dat_bits_tagOp;
  wire [7:0] io_chi_rx_dat_bits_tag;
  wire [1:0] io_chi_rx_dat_bits_tu;
  wire  io_chi_rx_dat_bits_traceTag;
  wire [3:0] io_chi_rx_dat_bits_rsvdc;
  wire [31:0] io_chi_rx_dat_bits_be;
  logic [255:0] io_chi_rx_dat_bits_data;
  logic [31:0] io_chi_rx_dat_bits_dataCheck;
  wire [3:0] io_chi_rx_dat_bits_poison;
  wire  io_chi_rx_snp_ready;
  wire  io_chi_rx_snp_valid;
  wire [3:0] io_chi_rx_snp_bits_qos;
  wire [10:0] io_chi_rx_snp_bits_srcID;
  wire [11:0] io_chi_rx_snp_bits_txnID;
  wire [10:0] io_chi_rx_snp_bits_fwdNID;
  wire [11:0] io_chi_rx_snp_bits_fwdTxnID;
  wire [4:0] io_chi_rx_snp_bits_opcode;
  wire [44:0] io_chi_rx_snp_bits_addr;
  wire  io_chi_rx_snp_bits_ns;
  wire  io_chi_rx_snp_bits_doNotGoToSD;
  wire  io_chi_rx_snp_bits_retToSrc;
  wire  io_chi_rx_snp_bits_traceTag;
  wire  io_chi_rx_snp_bits_mpam_perfMonGroup;
  wire [8:0] io_chi_rx_snp_bits_mpam_partID;
  wire  io_chi_rx_snp_bits_mpam_mpamNS;
  wire [10:0] io_nodeId;

  wire  io_l2Write_0_valid;
  wire  io_l2Write_0_ready;
  wire  io_l2Write_0_fire;
  wire  io_l2Write_0_isWrite;
  wire [3:0] io_l2Write_0_opcode;
  wire [2:0] io_l2Write_0_size;
  wire [47:0] io_l2Write_0_address;
  wire  io_l2Write_0_source;
  wire [4:0] io_l2Write_0_reqSource;
  wire [63:0] io_l2Write_0_ameIndex;
  wire [1:0] io_l2Write_0_matrix;
  wire [31:0] io_l2Write_0_mask;
  wire [255:0] io_l2Write_0_data;
  wire  io_l2Write_0_corrupt;
  wire  io_l2Write_0_first;
  wire  io_l2Write_0_last;
  wire [47:0] io_l2Write_0_beatAddress;
  wire  io_l2Write_1_valid;
  wire  io_l2Write_1_ready;
  wire  io_l2Write_1_fire;
  wire  io_l2Write_1_isWrite;
  wire [3:0] io_l2Write_1_opcode;
  wire [2:0] io_l2Write_1_size;
  wire [47:0] io_l2Write_1_address;
  wire  io_l2Write_1_source;
  wire [4:0] io_l2Write_1_reqSource;
  wire [63:0] io_l2Write_1_ameIndex;
  wire [1:0] io_l2Write_1_matrix;
  wire [31:0] io_l2Write_1_mask;
  wire [255:0] io_l2Write_1_data;
  wire  io_l2Write_1_corrupt;
  wire  io_l2Write_1_first;
  wire  io_l2Write_1_last;
  wire [47:0] io_l2Write_1_beatAddress;
  wire  io_l2Write_2_valid;
  wire  io_l2Write_2_ready;
  wire  io_l2Write_2_fire;
  wire  io_l2Write_2_isWrite;
  wire [3:0] io_l2Write_2_opcode;
  wire [2:0] io_l2Write_2_size;
  wire [47:0] io_l2Write_2_address;
  wire  io_l2Write_2_source;
  wire [4:0] io_l2Write_2_reqSource;
  wire [63:0] io_l2Write_2_ameIndex;
  wire [1:0] io_l2Write_2_matrix;
  wire [31:0] io_l2Write_2_mask;
  wire [255:0] io_l2Write_2_data;
  wire  io_l2Write_2_corrupt;
  wire  io_l2Write_2_first;
  wire  io_l2Write_2_last;
  wire [47:0] io_l2Write_2_beatAddress;
  wire  io_l2Write_3_valid;
  wire  io_l2Write_3_ready;
  wire  io_l2Write_3_fire;
  wire  io_l2Write_3_isWrite;
  wire [3:0] io_l2Write_3_opcode;
  wire [2:0] io_l2Write_3_size;
  wire [47:0] io_l2Write_3_address;
  wire  io_l2Write_3_source;
  wire [4:0] io_l2Write_3_reqSource;
  wire [63:0] io_l2Write_3_ameIndex;
  wire [1:0] io_l2Write_3_matrix;
  wire [31:0] io_l2Write_3_mask;
  wire [255:0] io_l2Write_3_data;
  wire  io_l2Write_3_corrupt;
  wire  io_l2Write_3_first;
  wire  io_l2Write_3_last;
  wire [47:0] io_l2Write_3_beatAddress;
  wire  io_l2Write_4_valid;
  wire  io_l2Write_4_ready;
  wire  io_l2Write_4_fire;
  wire  io_l2Write_4_isWrite;
  wire [3:0] io_l2Write_4_opcode;
  wire [2:0] io_l2Write_4_size;
  wire [47:0] io_l2Write_4_address;
  wire  io_l2Write_4_source;
  wire [4:0] io_l2Write_4_reqSource;
  wire [63:0] io_l2Write_4_ameIndex;
  wire [1:0] io_l2Write_4_matrix;
  wire [31:0] io_l2Write_4_mask;
  wire [255:0] io_l2Write_4_data;
  wire  io_l2Write_4_corrupt;
  wire  io_l2Write_4_first;
  wire  io_l2Write_4_last;
  wire [47:0] io_l2Write_4_beatAddress;
  wire  io_l2Write_5_valid;
  wire  io_l2Write_5_ready;
  wire  io_l2Write_5_fire;
  wire  io_l2Write_5_isWrite;
  wire [3:0] io_l2Write_5_opcode;
  wire [2:0] io_l2Write_5_size;
  wire [47:0] io_l2Write_5_address;
  wire  io_l2Write_5_source;
  wire [4:0] io_l2Write_5_reqSource;
  wire [63:0] io_l2Write_5_ameIndex;
  wire [1:0] io_l2Write_5_matrix;
  wire [31:0] io_l2Write_5_mask;
  wire [255:0] io_l2Write_5_data;
  wire  io_l2Write_5_corrupt;
  wire  io_l2Write_5_first;
  wire  io_l2Write_5_last;
  wire [47:0] io_l2Write_5_beatAddress;
  wire  io_l2Write_6_valid;
  wire  io_l2Write_6_ready;
  wire  io_l2Write_6_fire;
  wire  io_l2Write_6_isWrite;
  wire [3:0] io_l2Write_6_opcode;
  wire [2:0] io_l2Write_6_size;
  wire [47:0] io_l2Write_6_address;
  wire  io_l2Write_6_source;
  wire [4:0] io_l2Write_6_reqSource;
  wire [63:0] io_l2Write_6_ameIndex;
  wire [1:0] io_l2Write_6_matrix;
  wire [31:0] io_l2Write_6_mask;
  wire [255:0] io_l2Write_6_data;
  wire  io_l2Write_6_corrupt;
  wire  io_l2Write_6_first;
  wire  io_l2Write_6_last;
  wire [47:0] io_l2Write_6_beatAddress;
  wire  io_l2Write_7_valid;
  wire  io_l2Write_7_ready;
  wire  io_l2Write_7_fire;
  wire  io_l2Write_7_isWrite;
  wire [3:0] io_l2Write_7_opcode;
  wire [2:0] io_l2Write_7_size;
  wire [47:0] io_l2Write_7_address;
  wire  io_l2Write_7_source;
  wire [4:0] io_l2Write_7_reqSource;
  wire [63:0] io_l2Write_7_ameIndex;
  wire [1:0] io_l2Write_7_matrix;
  wire [31:0] io_l2Write_7_mask;
  wire [255:0] io_l2Write_7_data;
  wire  io_l2Write_7_corrupt;
  wire  io_l2Write_7_first;
  wire  io_l2Write_7_last;
  wire [47:0] io_l2Write_7_beatAddress;

  wire [31:0] mrelease_bits;

  // SN never sends snoops / source attributes the model does not use.
  assign io_chi_rx_dat_bits_be = '0;
  assign io_chi_rx_dat_bits_cBusy = '0;
  assign io_chi_rx_dat_bits_ccID = '0;
  assign io_chi_rx_dat_bits_dbID = '0;
  assign io_chi_rx_dat_bits_homeNID = '0;
  assign io_chi_rx_dat_bits_poison = '0;
  assign io_chi_rx_dat_bits_qos = '0;
  assign io_chi_rx_dat_bits_resp = '0;
  assign io_chi_rx_dat_bits_respErr = '0;
  assign io_chi_rx_dat_bits_rsvdc = '0;
  assign io_chi_rx_dat_bits_srcID = '0;
  assign io_chi_rx_dat_bits_tag = '0;
  assign io_chi_rx_dat_bits_tagOp = '0;
  assign io_chi_rx_dat_bits_tgtID = '0;
  assign io_chi_rx_dat_bits_traceTag = '0;
  assign io_chi_rx_dat_bits_tu = '0;
  assign io_chi_rx_rsp_bits_cBusy = '0;
  assign io_chi_rx_rsp_bits_fwdState = '0;
  assign io_chi_rx_rsp_bits_pCrdType = '0;
  assign io_chi_rx_rsp_bits_qos = '0;
  assign io_chi_rx_rsp_bits_resp = '0;
  assign io_chi_rx_rsp_bits_respErr = '0;
  assign io_chi_rx_rsp_bits_srcID = '0;
  assign io_chi_rx_rsp_bits_tagOp = '0;
  assign io_chi_rx_rsp_bits_tgtID = '0;
  assign io_chi_rx_rsp_bits_traceTag = '0;
  assign io_chi_rx_snp_bits_addr = '0;
  assign io_chi_rx_snp_bits_doNotGoToSD = '0;
  assign io_chi_rx_snp_bits_fwdNID = '0;
  assign io_chi_rx_snp_bits_fwdTxnID = '0;
  assign io_chi_rx_snp_bits_mpam_mpamNS = '0;
  assign io_chi_rx_snp_bits_mpam_partID = '0;
  assign io_chi_rx_snp_bits_mpam_perfMonGroup = '0;
  assign io_chi_rx_snp_bits_ns = '0;
  assign io_chi_rx_snp_bits_opcode = '0;
  assign io_chi_rx_snp_bits_qos = '0;
  assign io_chi_rx_snp_bits_retToSrc = '0;
  assign io_chi_rx_snp_bits_srcID = '0;
  assign io_chi_rx_snp_bits_traceTag = '0;
  assign io_chi_rx_snp_bits_txnID = '0;
  assign io_chi_rx_snp_valid = '0;
  assign io_nodeId = '0;


  TestTopWithL2 dut (
    .io_ctrl2top_minitClear(1'b0),
    .io_ctrl2top_resetReady(),
    .io_ctrl2top_minitClearAck(),
    .io_ctrl2top_mrelease_ready(1'b1),
    .io_ctrl2top_mrelease_bits_flagsValid(),
    .io_ctrl2top_mrelease_bits_flags(),
    .io_l2Write_0_valid(io_l2Write_0_valid),
    .io_l2Write_0_ready(io_l2Write_0_ready),
    .io_l2Write_0_fire(io_l2Write_0_fire),
    .io_l2Write_0_isWrite(io_l2Write_0_isWrite),
    .io_l2Write_0_opcode(io_l2Write_0_opcode),
    .io_l2Write_0_size(io_l2Write_0_size),
    .io_l2Write_0_address(io_l2Write_0_address),
    .io_l2Write_0_source(io_l2Write_0_source),
    .io_l2Write_0_reqSource(io_l2Write_0_reqSource),
    .io_l2Write_0_ameIndex(io_l2Write_0_ameIndex),
    .io_l2Write_0_matrix(io_l2Write_0_matrix),
    .io_l2Write_0_mask(io_l2Write_0_mask),
    .io_l2Write_0_data(io_l2Write_0_data),
    .io_l2Write_0_corrupt(io_l2Write_0_corrupt),
    .io_l2Write_0_first(io_l2Write_0_first),
    .io_l2Write_0_last(io_l2Write_0_last),
    .io_l2Write_0_beatAddress(io_l2Write_0_beatAddress),
    .io_l2Write_1_valid(io_l2Write_1_valid),
    .io_l2Write_1_ready(io_l2Write_1_ready),
    .io_l2Write_1_fire(io_l2Write_1_fire),
    .io_l2Write_1_isWrite(io_l2Write_1_isWrite),
    .io_l2Write_1_opcode(io_l2Write_1_opcode),
    .io_l2Write_1_size(io_l2Write_1_size),
    .io_l2Write_1_address(io_l2Write_1_address),
    .io_l2Write_1_source(io_l2Write_1_source),
    .io_l2Write_1_reqSource(io_l2Write_1_reqSource),
    .io_l2Write_1_ameIndex(io_l2Write_1_ameIndex),
    .io_l2Write_1_matrix(io_l2Write_1_matrix),
    .io_l2Write_1_mask(io_l2Write_1_mask),
    .io_l2Write_1_data(io_l2Write_1_data),
    .io_l2Write_1_corrupt(io_l2Write_1_corrupt),
    .io_l2Write_1_first(io_l2Write_1_first),
    .io_l2Write_1_last(io_l2Write_1_last),
    .io_l2Write_1_beatAddress(io_l2Write_1_beatAddress),
    .io_l2Write_2_valid(io_l2Write_2_valid),
    .io_l2Write_2_ready(io_l2Write_2_ready),
    .io_l2Write_2_fire(io_l2Write_2_fire),
    .io_l2Write_2_isWrite(io_l2Write_2_isWrite),
    .io_l2Write_2_opcode(io_l2Write_2_opcode),
    .io_l2Write_2_size(io_l2Write_2_size),
    .io_l2Write_2_address(io_l2Write_2_address),
    .io_l2Write_2_source(io_l2Write_2_source),
    .io_l2Write_2_reqSource(io_l2Write_2_reqSource),
    .io_l2Write_2_ameIndex(io_l2Write_2_ameIndex),
    .io_l2Write_2_matrix(io_l2Write_2_matrix),
    .io_l2Write_2_mask(io_l2Write_2_mask),
    .io_l2Write_2_data(io_l2Write_2_data),
    .io_l2Write_2_corrupt(io_l2Write_2_corrupt),
    .io_l2Write_2_first(io_l2Write_2_first),
    .io_l2Write_2_last(io_l2Write_2_last),
    .io_l2Write_2_beatAddress(io_l2Write_2_beatAddress),
    .io_l2Write_3_valid(io_l2Write_3_valid),
    .io_l2Write_3_ready(io_l2Write_3_ready),
    .io_l2Write_3_fire(io_l2Write_3_fire),
    .io_l2Write_3_isWrite(io_l2Write_3_isWrite),
    .io_l2Write_3_opcode(io_l2Write_3_opcode),
    .io_l2Write_3_size(io_l2Write_3_size),
    .io_l2Write_3_address(io_l2Write_3_address),
    .io_l2Write_3_source(io_l2Write_3_source),
    .io_l2Write_3_reqSource(io_l2Write_3_reqSource),
    .io_l2Write_3_ameIndex(io_l2Write_3_ameIndex),
    .io_l2Write_3_matrix(io_l2Write_3_matrix),
    .io_l2Write_3_mask(io_l2Write_3_mask),
    .io_l2Write_3_data(io_l2Write_3_data),
    .io_l2Write_3_corrupt(io_l2Write_3_corrupt),
    .io_l2Write_3_first(io_l2Write_3_first),
    .io_l2Write_3_last(io_l2Write_3_last),
    .io_l2Write_3_beatAddress(io_l2Write_3_beatAddress),
    .io_l2Write_4_valid(io_l2Write_4_valid),
    .io_l2Write_4_ready(io_l2Write_4_ready),
    .io_l2Write_4_fire(io_l2Write_4_fire),
    .io_l2Write_4_isWrite(io_l2Write_4_isWrite),
    .io_l2Write_4_opcode(io_l2Write_4_opcode),
    .io_l2Write_4_size(io_l2Write_4_size),
    .io_l2Write_4_address(io_l2Write_4_address),
    .io_l2Write_4_source(io_l2Write_4_source),
    .io_l2Write_4_reqSource(io_l2Write_4_reqSource),
    .io_l2Write_4_ameIndex(io_l2Write_4_ameIndex),
    .io_l2Write_4_matrix(io_l2Write_4_matrix),
    .io_l2Write_4_mask(io_l2Write_4_mask),
    .io_l2Write_4_data(io_l2Write_4_data),
    .io_l2Write_4_corrupt(io_l2Write_4_corrupt),
    .io_l2Write_4_first(io_l2Write_4_first),
    .io_l2Write_4_last(io_l2Write_4_last),
    .io_l2Write_4_beatAddress(io_l2Write_4_beatAddress),
    .io_l2Write_5_valid(io_l2Write_5_valid),
    .io_l2Write_5_ready(io_l2Write_5_ready),
    .io_l2Write_5_fire(io_l2Write_5_fire),
    .io_l2Write_5_isWrite(io_l2Write_5_isWrite),
    .io_l2Write_5_opcode(io_l2Write_5_opcode),
    .io_l2Write_5_size(io_l2Write_5_size),
    .io_l2Write_5_address(io_l2Write_5_address),
    .io_l2Write_5_source(io_l2Write_5_source),
    .io_l2Write_5_reqSource(io_l2Write_5_reqSource),
    .io_l2Write_5_ameIndex(io_l2Write_5_ameIndex),
    .io_l2Write_5_matrix(io_l2Write_5_matrix),
    .io_l2Write_5_mask(io_l2Write_5_mask),
    .io_l2Write_5_data(io_l2Write_5_data),
    .io_l2Write_5_corrupt(io_l2Write_5_corrupt),
    .io_l2Write_5_first(io_l2Write_5_first),
    .io_l2Write_5_last(io_l2Write_5_last),
    .io_l2Write_5_beatAddress(io_l2Write_5_beatAddress),
    .io_l2Write_6_valid(io_l2Write_6_valid),
    .io_l2Write_6_ready(io_l2Write_6_ready),
    .io_l2Write_6_fire(io_l2Write_6_fire),
    .io_l2Write_6_isWrite(io_l2Write_6_isWrite),
    .io_l2Write_6_opcode(io_l2Write_6_opcode),
    .io_l2Write_6_size(io_l2Write_6_size),
    .io_l2Write_6_address(io_l2Write_6_address),
    .io_l2Write_6_source(io_l2Write_6_source),
    .io_l2Write_6_reqSource(io_l2Write_6_reqSource),
    .io_l2Write_6_ameIndex(io_l2Write_6_ameIndex),
    .io_l2Write_6_matrix(io_l2Write_6_matrix),
    .io_l2Write_6_mask(io_l2Write_6_mask),
    .io_l2Write_6_data(io_l2Write_6_data),
    .io_l2Write_6_corrupt(io_l2Write_6_corrupt),
    .io_l2Write_6_first(io_l2Write_6_first),
    .io_l2Write_6_last(io_l2Write_6_last),
    .io_l2Write_6_beatAddress(io_l2Write_6_beatAddress),
    .io_l2Write_7_valid(io_l2Write_7_valid),
    .io_l2Write_7_ready(io_l2Write_7_ready),
    .io_l2Write_7_fire(io_l2Write_7_fire),
    .io_l2Write_7_isWrite(io_l2Write_7_isWrite),
    .io_l2Write_7_opcode(io_l2Write_7_opcode),
    .io_l2Write_7_size(io_l2Write_7_size),
    .io_l2Write_7_address(io_l2Write_7_address),
    .io_l2Write_7_source(io_l2Write_7_source),
    .io_l2Write_7_reqSource(io_l2Write_7_reqSource),
    .io_l2Write_7_ameIndex(io_l2Write_7_ameIndex),
    .io_l2Write_7_matrix(io_l2Write_7_matrix),
    .io_l2Write_7_mask(io_l2Write_7_mask),
    .io_l2Write_7_data(io_l2Write_7_data),
    .io_l2Write_7_corrupt(io_l2Write_7_corrupt),
    .io_l2Write_7_first(io_l2Write_7_first),
    .io_l2Write_7_last(io_l2Write_7_last),
    .io_l2Write_7_beatAddress(io_l2Write_7_beatAddress),
    .*
  );

  assign mrelease_bits = {
    dut.io_ctrl2top_mrelease_bits_msyncRd_31,
    dut.io_ctrl2top_mrelease_bits_msyncRd_30,
    dut.io_ctrl2top_mrelease_bits_msyncRd_29,
    dut.io_ctrl2top_mrelease_bits_msyncRd_28,
    dut.io_ctrl2top_mrelease_bits_msyncRd_27,
    dut.io_ctrl2top_mrelease_bits_msyncRd_26,
    dut.io_ctrl2top_mrelease_bits_msyncRd_25,
    dut.io_ctrl2top_mrelease_bits_msyncRd_24,
    dut.io_ctrl2top_mrelease_bits_msyncRd_23,
    dut.io_ctrl2top_mrelease_bits_msyncRd_22,
    dut.io_ctrl2top_mrelease_bits_msyncRd_21,
    dut.io_ctrl2top_mrelease_bits_msyncRd_20,
    dut.io_ctrl2top_mrelease_bits_msyncRd_19,
    dut.io_ctrl2top_mrelease_bits_msyncRd_18,
    dut.io_ctrl2top_mrelease_bits_msyncRd_17,
    dut.io_ctrl2top_mrelease_bits_msyncRd_16,
    dut.io_ctrl2top_mrelease_bits_msyncRd_15,
    dut.io_ctrl2top_mrelease_bits_msyncRd_14,
    dut.io_ctrl2top_mrelease_bits_msyncRd_13,
    dut.io_ctrl2top_mrelease_bits_msyncRd_12,
    dut.io_ctrl2top_mrelease_bits_msyncRd_11,
    dut.io_ctrl2top_mrelease_bits_msyncRd_10,
    dut.io_ctrl2top_mrelease_bits_msyncRd_9,
    dut.io_ctrl2top_mrelease_bits_msyncRd_8,
    dut.io_ctrl2top_mrelease_bits_msyncRd_7,
    dut.io_ctrl2top_mrelease_bits_msyncRd_6,
    dut.io_ctrl2top_mrelease_bits_msyncRd_5,
    dut.io_ctrl2top_mrelease_bits_msyncRd_4,
    dut.io_ctrl2top_mrelease_bits_msyncRd_3,
    dut.io_ctrl2top_mrelease_bits_msyncRd_2,
    dut.io_ctrl2top_mrelease_bits_msyncRd_1,
    dut.io_ctrl2top_mrelease_bits_msyncRd_0
  };

  import "DPI-C" function void cute_vcs_l2_init(input string case_path);
  import "DPI-C" function void cute_vcs_l2_drive(
    output logic reset, output logic ctrl_reset,
    output logic amu_valid, output logic [1:0] amu_op,
    output logic [149:0] amu_data,
    output logic tx_req_ready, output logic tx_rsp_ready,
    output logic tx_dat_ready,
    output logic rx_rsp_valid, output logic [4:0] rx_rsp_opcode,
    output logic [11:0] rx_rsp_txn, output logic [11:0] rx_rsp_dbid,
    output logic rx_dat_valid, output logic [3:0] rx_dat_opcode,
    output logic [11:0] rx_dat_txn, output logic [1:0] rx_dat_dataid,
    output logic [3:0] rx_dat_datasrc, output logic [255:0] rx_dat_data,
    output logic [31:0] rx_dat_check
  );
  import "DPI-C" function void cute_vcs_l2_observe(
    input logic amu_ready, input logic mrelease_valid,
    input logic [31:0] mrelease,
    input logic task_busy,
    input logic tx_req_valid, input logic [6:0] tx_req_opcode,
    input logic [11:0] tx_req_txn, input logic [2:0] tx_req_size,
    input logic [47:0] tx_req_addr,
    input logic tx_rsp_valid, input logic [4:0] tx_rsp_opcode,
    input logic [11:0] tx_rsp_txn,
    input logic tx_dat_valid, input logic [3:0] tx_dat_opcode,
    input logic [11:0] tx_dat_txn, input logic [1:0] tx_dat_dataid,
    input logic [31:0] tx_dat_be, input logic [31:0] tx_dat_check,
    input logic [255:0] tx_dat_data,
    input logic rx_rsp_ready, input logic rx_dat_ready
  );
  import "DPI-C" function void cute_vcs_l2_observe_write(
    input logic fire, input logic is_write,
    input logic [47:0] beat_address,
    input logic [31:0] mask, input logic [255:0] data
  );
  import "DPI-C" function bit cute_vcs_l2_done();
  import "DPI-C" function bit cute_vcs_l2_passed();
  import "DPI-C" function string cute_vcs_l2_message();

  string case_path;

  initial begin
    clock = 1'b0;
    if (!$value$plusargs("CUTE_CASE=%s", case_path)) begin
      $fatal(1, "CUTE_CASE plusarg is required");
    end
    cute_vcs_l2_init(case_path);
    cute_vcs_l2_drive(
      reset, io_ctrl2top_reset, io_ctrl2top_amuCtrl_valid,
      io_ctrl2top_amuCtrl_bits_op, io_ctrl2top_amuCtrl_bits_data,
      io_chi_tx_req_ready, io_chi_tx_rsp_ready, io_chi_tx_dat_ready,
      io_chi_rx_rsp_valid, io_chi_rx_rsp_bits_opcode,
      io_chi_rx_rsp_bits_txnID, io_chi_rx_rsp_bits_dbID,
      io_chi_rx_dat_valid, io_chi_rx_dat_bits_opcode,
      io_chi_rx_dat_bits_txnID, io_chi_rx_dat_bits_dataID,
      io_chi_rx_dat_bits_dataSource, io_chi_rx_dat_bits_data,
      io_chi_rx_dat_bits_dataCheck
    );
  end

  always #5 clock = ~clock;

  always @(negedge clock) begin
    #1ps;
    cute_vcs_l2_drive(
      reset, io_ctrl2top_reset, io_ctrl2top_amuCtrl_valid,
      io_ctrl2top_amuCtrl_bits_op, io_ctrl2top_amuCtrl_bits_data,
      io_chi_tx_req_ready, io_chi_tx_rsp_ready, io_chi_tx_dat_ready,
      io_chi_rx_rsp_valid, io_chi_rx_rsp_bits_opcode,
      io_chi_rx_rsp_bits_txnID, io_chi_rx_rsp_bits_dbID,
      io_chi_rx_dat_valid, io_chi_rx_dat_bits_opcode,
      io_chi_rx_dat_bits_txnID, io_chi_rx_dat_bits_dataID,
      io_chi_rx_dat_bits_dataSource, io_chi_rx_dat_bits_data,
      io_chi_rx_dat_bits_dataCheck
    );
  end

  // Observe during the active region of the rising edge, before sequential
  // logic advances -- the same pre-edge handshake point the Verilator harness
  // uses while its clock is low.
  always @(posedge clock) begin
    cute_vcs_l2_observe_write(io_l2Write_0_fire, io_l2Write_0_isWrite,
      io_l2Write_0_beatAddress, io_l2Write_0_mask, io_l2Write_0_data);
    cute_vcs_l2_observe_write(io_l2Write_1_fire, io_l2Write_1_isWrite,
      io_l2Write_1_beatAddress, io_l2Write_1_mask, io_l2Write_1_data);
    cute_vcs_l2_observe_write(io_l2Write_2_fire, io_l2Write_2_isWrite,
      io_l2Write_2_beatAddress, io_l2Write_2_mask, io_l2Write_2_data);
    cute_vcs_l2_observe_write(io_l2Write_3_fire, io_l2Write_3_isWrite,
      io_l2Write_3_beatAddress, io_l2Write_3_mask, io_l2Write_3_data);
    cute_vcs_l2_observe_write(io_l2Write_4_fire, io_l2Write_4_isWrite,
      io_l2Write_4_beatAddress, io_l2Write_4_mask, io_l2Write_4_data);
    cute_vcs_l2_observe_write(io_l2Write_5_fire, io_l2Write_5_isWrite,
      io_l2Write_5_beatAddress, io_l2Write_5_mask, io_l2Write_5_data);
    cute_vcs_l2_observe_write(io_l2Write_6_fire, io_l2Write_6_isWrite,
      io_l2Write_6_beatAddress, io_l2Write_6_mask, io_l2Write_6_data);
    cute_vcs_l2_observe_write(io_l2Write_7_fire, io_l2Write_7_isWrite,
      io_l2Write_7_beatAddress, io_l2Write_7_mask, io_l2Write_7_data);
    cute_vcs_l2_observe(
      io_ctrl2top_amuCtrl_ready, io_ctrl2top_mrelease_valid, mrelease_bits,
      io_verification_task_busy,
      io_chi_tx_req_valid, io_chi_tx_req_bits_opcode,
      io_chi_tx_req_bits_txnID, io_chi_tx_req_bits_size,
      io_chi_tx_req_bits_addr,
      io_chi_tx_rsp_valid, io_chi_tx_rsp_bits_opcode,
      io_chi_tx_rsp_bits_txnID,
      io_chi_tx_dat_valid, io_chi_tx_dat_bits_opcode,
      io_chi_tx_dat_bits_txnID, io_chi_tx_dat_bits_dataID,
      io_chi_tx_dat_bits_be, io_chi_tx_dat_bits_dataCheck,
      io_chi_tx_dat_bits_data,
      io_chi_rx_rsp_ready, io_chi_rx_dat_ready
    );
    if (cute_vcs_l2_done()) begin
      if (!cute_vcs_l2_passed()) $fatal(1, "%s", cute_vcs_l2_message());
      $display("%s", cute_vcs_l2_message());
      $finish;
    end
  end
endmodule
