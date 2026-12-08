// slang-ir-lower-min-precision.h
#pragma once

namespace Slang
{
struct IRModule;

/// Lower 16-bit floating-point and integer types (`half`, `int16_t`, `uint16_t`) to their
/// 32-bit equivalents throughout `module`.
///
/// This implements `-min-precision-as-32bit`: the 16-bit types stay distinct from the 32-bit
/// types for overload resolution, and this pass then compiles them at 32-bit precision, as DXC
/// compiles minimum-precision types by default (no `-enable-16bit-types`). Literals typed by a
/// lowered type are retyped in place. Every 16-bit type in the module is lowered. The pass must
/// run before any target-specific legalization that could introduce or depend on 16-bit types.
///
/// If `lowerHalf` is false (`-wgsl-half-alias`), `half` is kept and only the 16-bit integer types
/// are lowered.
void lowerMinPrecisionTypes(IRModule* module, bool lowerHalf);

} // namespace Slang
