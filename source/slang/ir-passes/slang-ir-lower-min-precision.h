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
void lowerMinPrecisionTypes(IRModule* module);

} // namespace Slang
