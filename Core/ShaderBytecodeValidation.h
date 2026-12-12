#pragma once

#include <cstddef>
#include <cstdint>

#include "ShaderStage.h"

namespace xxmi::core {

// Structural DXBC validation before passing cached bytes to a disassembler or driver.
// Returns the code chunk's version token; does not validate instructions.
bool shader_bytecode_dxbc_version(const void *data, size_t size, uint32_t *version);

// True if the bytes are structurally valid DXBC for the given stage:
bool shader_bytecode_matches_stage(const void *data, size_t size, ShaderStage stage);

} // namespace xxmi::core
