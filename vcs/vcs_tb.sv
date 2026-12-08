`timescale 1ns/1ps

module cute_vcs_tb;
  logic clock;
  logic reset;
  logic io_ctrl2top_reset;
  wire io_ctrl2top_amuCtrl_ready;
  logic io_ctrl2top_amuCtrl_valid;
  logic [1:0] io_ctrl2top_amuCtrl_bits_op;
  logic [149:0] io_ctrl2top_amuCtrl_bits_data;
  wire io_ctrl2top_mrelease_valid;
  wire [31:0] mrelease_bits;
  wire io_matrix_data_in_ready;
  logic io_matrix_data_in_valid;
  logic [63:0] io_matrix_data_in_bits_sourceId;
  logic [511:0] io_matrix_data_in_bits_data_data;
  logic [2:0] io_matrix_data_in_bits_channel;
  wire io_verification_task_busy;

  logic slave_port_0_0_a_ready;
  wire slave_port_0_0_a_valid;
  wire [3:0] slave_port_0_0_a_bits_opcode;
  wire [2:0] slave_port_0_0_a_bits_param;
  wire [2:0] slave_port_0_0_a_bits_size;
  wire [4:0] slave_port_0_0_a_bits_source;
  wire [47:0] slave_port_0_0_a_bits_address;
  wire [63:0] slave_port_0_0_a_bits_user_AmeIndex;
  wire [1:0] slave_port_0_0_a_bits_user_matrix;
  wire [31:0] slave_port_0_0_a_bits_mask;
  wire [255:0] slave_port_0_0_a_bits_data;
  wire slave_port_0_0_a_bits_corrupt;
  wire slave_port_0_0_d_ready;
  logic slave_port_0_0_d_valid;
  logic [3:0] slave_port_0_0_d_bits_opcode;
  logic [1:0] slave_port_0_0_d_bits_param;
  logic [2:0] slave_port_0_0_d_bits_size;
  logic [4:0] slave_port_0_0_d_bits_source;
  logic slave_port_0_0_d_bits_sink;
  logic slave_port_0_0_d_bits_denied;
  logic [63:0] slave_port_0_0_d_bits_user_AmeIndex;
  logic [255:0] slave_port_0_0_d_bits_data;
  logic slave_port_0_0_d_bits_corrupt;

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

  TestTop dut (
    .clock(clock),
    .reset(reset),
    .io_ctrl2top_reset(io_ctrl2top_reset),
    .io_ctrl2top_minitClear(1'b0),
    .io_ctrl2top_resetReady(),
    .io_ctrl2top_minitClearAck(),
    .io_ctrl2top_amuCtrl_ready(io_ctrl2top_amuCtrl_ready),
    .io_ctrl2top_amuCtrl_valid(io_ctrl2top_amuCtrl_valid),
    .io_ctrl2top_amuCtrl_bits_op(io_ctrl2top_amuCtrl_bits_op),
    .io_ctrl2top_amuCtrl_bits_data(io_ctrl2top_amuCtrl_bits_data),
    .io_ctrl2top_mrelease_ready(1'b1),
    .io_ctrl2top_mrelease_valid(io_ctrl2top_mrelease_valid),
    .io_ctrl2top_mrelease_bits_msyncRd_0(),
    .io_ctrl2top_mrelease_bits_msyncRd_1(),
    .io_ctrl2top_mrelease_bits_msyncRd_2(),
    .io_ctrl2top_mrelease_bits_msyncRd_3(),
    .io_ctrl2top_mrelease_bits_msyncRd_4(),
    .io_ctrl2top_mrelease_bits_msyncRd_5(),
    .io_ctrl2top_mrelease_bits_msyncRd_6(),
    .io_ctrl2top_mrelease_bits_msyncRd_7(),
    .io_ctrl2top_mrelease_bits_msyncRd_8(),
    .io_ctrl2top_mrelease_bits_msyncRd_9(),
    .io_ctrl2top_mrelease_bits_msyncRd_10(),
    .io_ctrl2top_mrelease_bits_msyncRd_11(),
    .io_ctrl2top_mrelease_bits_msyncRd_12(),
    .io_ctrl2top_mrelease_bits_msyncRd_13(),
    .io_ctrl2top_mrelease_bits_msyncRd_14(),
    .io_ctrl2top_mrelease_bits_msyncRd_15(),
    .io_ctrl2top_mrelease_bits_msyncRd_16(),
    .io_ctrl2top_mrelease_bits_msyncRd_17(),
    .io_ctrl2top_mrelease_bits_msyncRd_18(),
    .io_ctrl2top_mrelease_bits_msyncRd_19(),
    .io_ctrl2top_mrelease_bits_msyncRd_20(),
    .io_ctrl2top_mrelease_bits_msyncRd_21(),
    .io_ctrl2top_mrelease_bits_msyncRd_22(),
    .io_ctrl2top_mrelease_bits_msyncRd_23(),
    .io_ctrl2top_mrelease_bits_msyncRd_24(),
    .io_ctrl2top_mrelease_bits_msyncRd_25(),
    .io_ctrl2top_mrelease_bits_msyncRd_26(),
    .io_ctrl2top_mrelease_bits_msyncRd_27(),
    .io_ctrl2top_mrelease_bits_msyncRd_28(),
    .io_ctrl2top_mrelease_bits_msyncRd_29(),
    .io_ctrl2top_mrelease_bits_msyncRd_30(),
    .io_ctrl2top_mrelease_bits_msyncRd_31(),
    .io_ctrl2top_mrelease_bits_flagsValid(),
    .io_ctrl2top_mrelease_bits_flags(),
    .io_matrix_data_in_ready(io_matrix_data_in_ready),
    .io_matrix_data_in_valid(io_matrix_data_in_valid),
    .io_matrix_data_in_bits_sourceId(io_matrix_data_in_bits_sourceId),
    .io_matrix_data_in_bits_data_data(io_matrix_data_in_bits_data_data),
    .io_matrix_data_in_bits_channel(io_matrix_data_in_bits_channel),
    .io_verification_task_busy(io_verification_task_busy),
    .slave_port_0_0_a_ready(slave_port_0_0_a_ready),
    .slave_port_0_0_a_valid(slave_port_0_0_a_valid),
    .slave_port_0_0_a_bits_opcode(slave_port_0_0_a_bits_opcode),
    .slave_port_0_0_a_bits_param(slave_port_0_0_a_bits_param),
    .slave_port_0_0_a_bits_size(slave_port_0_0_a_bits_size),
    .slave_port_0_0_a_bits_source(slave_port_0_0_a_bits_source),
    .slave_port_0_0_a_bits_address(slave_port_0_0_a_bits_address),
    .slave_port_0_0_a_bits_user_AmeIndex(slave_port_0_0_a_bits_user_AmeIndex),
    .slave_port_0_0_a_bits_user_matrix(slave_port_0_0_a_bits_user_matrix),
    .slave_port_0_0_a_bits_mask(slave_port_0_0_a_bits_mask),
    .slave_port_0_0_a_bits_data(slave_port_0_0_a_bits_data),
    .slave_port_0_0_a_bits_corrupt(slave_port_0_0_a_bits_corrupt),
    .slave_port_0_0_d_ready(slave_port_0_0_d_ready),
    .slave_port_0_0_d_valid(slave_port_0_0_d_valid),
    .slave_port_0_0_d_bits_opcode(slave_port_0_0_d_bits_opcode),
    .slave_port_0_0_d_bits_param(slave_port_0_0_d_bits_param),
    .slave_port_0_0_d_bits_size(slave_port_0_0_d_bits_size),
    .slave_port_0_0_d_bits_source(slave_port_0_0_d_bits_source),
    .slave_port_0_0_d_bits_sink(slave_port_0_0_d_bits_sink),
    .slave_port_0_0_d_bits_denied(slave_port_0_0_d_bits_denied),
    .slave_port_0_0_d_bits_user_AmeIndex(slave_port_0_0_d_bits_user_AmeIndex),
    .slave_port_0_0_d_bits_data(slave_port_0_0_d_bits_data),
    .slave_port_0_0_d_bits_corrupt(slave_port_0_0_d_bits_corrupt)
  );

  import "DPI-C" function void cute_vcs_init(
    input string case_path, input string nemu_golden_path
  );
  import "DPI-C" function void cute_vcs_drive(
    output logic reset, output logic ctrl_reset,
    output logic amu_valid, output logic [1:0] amu_op,
    output logic [149:0] amu_data,
    output logic matrix_valid, output logic [63:0] matrix_source,
    output logic [511:0] matrix_data, output logic [2:0] matrix_channel,
    output logic a_ready,
    output logic d_valid, output logic [3:0] d_opcode,
    output logic [1:0] d_param, output logic [2:0] d_size,
    output logic [4:0] d_source, output logic [63:0] d_ame_index,
    output logic d_sink,
    output logic d_denied, output logic [255:0] d_data,
    output logic d_corrupt
  );
  import "DPI-C" function void cute_vcs_observe(
    input logic amu_ready, input logic mrelease_valid,
    input logic [31:0] mrelease,
    input logic matrix_ready, input logic task_busy,
    input logic a_valid, input logic [3:0] a_opcode,
    input logic [2:0] a_param, input logic [2:0] a_size,
    input logic [4:0] a_source, input logic [47:0] a_address,
    input logic [63:0] a_ame_index, input logic [1:0] a_matrix,
    input logic [31:0] a_mask, input logic [255:0] a_data,
    input logic a_corrupt, input logic d_ready
  );
  import "DPI-C" function bit cute_vcs_done();
  import "DPI-C" function bit cute_vcs_passed();
  import "DPI-C" function string cute_vcs_message();

  string case_path;
  string nemu_golden_path;

  initial begin
    clock = 1'b0;
`ifdef CUTE_NEMU_CTRL
    if (!$value$plusargs("CUTE_WORKLOAD=%s", case_path)) begin
      $fatal(1, "CUTE_WORKLOAD plusarg is required");
    end
    if (!$value$plusargs("CUTE_NEMU_CTRL=%s", nemu_golden_path)) begin
      $fatal(1, "CUTE_NEMU_CTRL plusarg is required");
    end
`else
    if (!$value$plusargs("CUTE_CASE=%s", case_path)) begin
      $fatal(1, "CUTE_CASE plusarg is required");
    end
    if (!$value$plusargs("CUTE_NEMU_GOLDEN=%s", nemu_golden_path)) begin
      nemu_golden_path = "";
    end
`endif
    cute_vcs_init(case_path, nemu_golden_path);
    cute_vcs_drive(
      reset, io_ctrl2top_reset, io_ctrl2top_amuCtrl_valid,
      io_ctrl2top_amuCtrl_bits_op, io_ctrl2top_amuCtrl_bits_data,
      io_matrix_data_in_valid, io_matrix_data_in_bits_sourceId,
      io_matrix_data_in_bits_data_data, io_matrix_data_in_bits_channel,
      slave_port_0_0_a_ready, slave_port_0_0_d_valid,
      slave_port_0_0_d_bits_opcode, slave_port_0_0_d_bits_param,
      slave_port_0_0_d_bits_size, slave_port_0_0_d_bits_source,
      slave_port_0_0_d_bits_user_AmeIndex,
      slave_port_0_0_d_bits_sink, slave_port_0_0_d_bits_denied,
      slave_port_0_0_d_bits_data, slave_port_0_0_d_bits_corrupt
    );
  end

  always #5 clock = ~clock;

  always @(negedge clock) begin
    #1ps;
    cute_vcs_drive(
      reset, io_ctrl2top_reset, io_ctrl2top_amuCtrl_valid,
      io_ctrl2top_amuCtrl_bits_op, io_ctrl2top_amuCtrl_bits_data,
      io_matrix_data_in_valid, io_matrix_data_in_bits_sourceId,
      io_matrix_data_in_bits_data_data, io_matrix_data_in_bits_channel,
      slave_port_0_0_a_ready, slave_port_0_0_d_valid,
      slave_port_0_0_d_bits_opcode, slave_port_0_0_d_bits_param,
      slave_port_0_0_d_bits_size, slave_port_0_0_d_bits_source,
      slave_port_0_0_d_bits_user_AmeIndex,
      slave_port_0_0_d_bits_sink, slave_port_0_0_d_bits_denied,
      slave_port_0_0_d_bits_data, slave_port_0_0_d_bits_corrupt
    );
  end

  // Observe during the active region of the rising edge, before sequential
  // logic advances.  This is the same pre-edge handshake point that the
  // Verilator harness uses while its clock is low.
  always @(posedge clock) begin
    cute_vcs_observe(
      io_ctrl2top_amuCtrl_ready, io_ctrl2top_mrelease_valid, mrelease_bits,
      io_matrix_data_in_ready, io_verification_task_busy,
      slave_port_0_0_a_valid, slave_port_0_0_a_bits_opcode,
      slave_port_0_0_a_bits_param, slave_port_0_0_a_bits_size,
      slave_port_0_0_a_bits_source, slave_port_0_0_a_bits_address,
      slave_port_0_0_a_bits_user_AmeIndex, slave_port_0_0_a_bits_user_matrix,
      slave_port_0_0_a_bits_mask, slave_port_0_0_a_bits_data,
      slave_port_0_0_a_bits_corrupt, slave_port_0_0_d_ready
    );
    if (cute_vcs_done()) begin
      if (!cute_vcs_passed()) $fatal(1, "%s", cute_vcs_message());
      $display("%s", cute_vcs_message());
      $finish;
    end
  end
endmodule
