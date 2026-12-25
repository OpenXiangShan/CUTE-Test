// Reviewed module-level FSM transition exclusions. See fsm_exclusions.sha256.

CHECKSUM: "1616570684 2160531745"
MODULE: AccMemoryLegacy
Fsm memorystore_state "3373550983"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h1->'h0 "1->0"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h2->'h1 "2->1"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h3->'h1 "3->1"

CHECKSUM: "1680587220 2671395561"
MODULE: CDataController
Fsm state "2671395561"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h2->'h1 "2->1"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h3->'h1 "3->1"

CHECKSUM: "911697461 4082328334"
MODULE: ScaleLoaderLegacy
Fsm state "4082328334"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h0->'h3 "0->3"

CHECKSUM: "1874656661 449842784"
MODULE: TrStorerLegacy
Fsm state "449842784"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h0->'h2 "0->2"
// Unhit in the 79-case shared/vcs/scale/int4 regression.
Transition 'h3->'h2 "3->2"
