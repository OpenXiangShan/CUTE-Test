#pragma once

#include <string>
#include <vector>

#include "sequence_format.h"

namespace cute {
namespace verification {

// Executes a semantic sequence with the direct NEMU provider and returns the
// final bytes written by every LSU store as scoreboard expectations.
bool generate_nemu_golden_expectations(
    const Sequence& sequence, const std::string& library_path,
    std::vector<SequenceMemoryExpect>* expectations, std::string* error);

}  // namespace verification
}  // namespace cute
