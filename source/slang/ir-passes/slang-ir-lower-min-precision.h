// slang-ir-lower-min-precision.h
#pragma once

namespace Slang
{
struct IRModule;

/// Lower 16-bit floating-point and integer types (`half`, `int16_t`, `uint16_t`) to their
/// 32-bit equivalents throughout `module`.
///
/// This implements `-min-precision-as-32bit`: HLSL minimum-precision types (`min16float`,
/// `min16int`, ...) are aliases of the 16-bit types so they stay distinct for overload
/// resolution, and this pass then compiles them at 32-bit precision, matching DXC's default
/// (no `-enable-16bit-types`) behavior. Literals typed by a lowered type are retyped in place.
///
/// Because minimum-precision types are aliases of the 16-bit types, the pass cannot tell a
/// user-written `half`/`int16_t`/`uint16_t` from a minimum-precision type: every 16-bit type in
/// the module is lowered. The pass must run before any target-specific legalization that could
/// introduce or depend on 16-bit types.
///
/// If `lowerHalf` is false (`-wgsl-half-alias`), `half` is kept and only the 16-bit integer types
/// are lowered.
void lowerMinPrecisionTypes(IRModule* module, bool lowerHalf);

} // namespace Slang
