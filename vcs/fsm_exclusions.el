// VCS FSM coverage exclusions for the current generated CUTE RTL.
//
// Policy:
// - Runtime reset is outside the supported workload model, so transitions
//   from an active state to reset/idle are not functional coverage targets.
// - Task starts are accepted only while idle, so active-to-init transitions
//   inferred from firtool's redundant last-connect assignments are unreachable.
// - Cute2TL.id_5_0 is a combinational source-ID priority selector, not an FSM.
//
// VCS module/FSM checksums record the RTL used to produce these entries. The
// runner enforces vcs/fsm_exclusions.sha256 because Q-2020.03-SP2 does not fail
// when an EL checksum is stale. Regenerate and review both files after RTL
// elaboration.

CHECKSUM: "191642781 2176969316"
MODULE: CDataController
Fsm calculate_state "2176969316"
Transition 'h1->'h0 "1->0"
Transition 'h2->'h0 "2->0"
Transition 'h2->'h1 "2->1"
Transition 'h3->'h1 "3->1"

CHECKSUM: "935975172 4249913941"
MODULE: BMemoryLoader
Fsm memoryload_state "4249913941"
Transition 'h1->'h0 "1->0"
Transition 'h2->'h0 "2->0"
Transition 'h2->'h1 "2->1"
Transition 'h3->'h0 "3->0"
Transition 'h3->'h1 "3->1"
Transition 'h4->'h1 "4->1"

CHECKSUM: "784766812 2176969316"
MODULE: BDataController
Fsm calculate_state "2176969316"
Transition 'h1->'h0 "1->0"
Transition 'h2->'h0 "2->0"
Transition 'h2->'h1 "2->1"
Transition 'h3->'h1 "3->1"

CHECKSUM: "1169734879 2268510213"
MODULE: Cute2TL
Fsm id_5_0 "639298503"

CHECKSUM: "1250653860 4249913941"
MODULE: AMemoryLoader
Fsm memoryload_state "4249913941"
Transition 'h1->'h0 "1->0"
Transition 'h2->'h0 "2->0"
Transition 'h2->'h1 "2->1"
Transition 'h3->'h0 "3->0"
Transition 'h3->'h1 "3->1"
Transition 'h4->'h1 "4->1"

CHECKSUM: "1407989715 2176969316"
MODULE: ADataController
Fsm calculate_state "2176969316"
Transition 'h1->'h0 "1->0"
Transition 'h2->'h0 "2->0"
Transition 'h2->'h1 "2->1"
Transition 'h3->'h1 "3->1"

CHECKSUM: "1031861987 3059988109"
MODULE: CMemoryLoader
Fsm memoryload_state "2528459950"
Transition 'h1->'h0 "1->0"
Transition 'h2->'h0 "2->0"
Transition 'h2->'h1 "2->1"
Transition 'h3->'h1 "3->1"
Fsm memorystore_state "3373550983"
Transition 'h1->'h0 "1->0"
Transition 'h2->'h0 "2->0"
Transition 'h2->'h1 "2->1"
Transition 'h3->'h1 "3->1"
