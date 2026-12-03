// slang-ir-wgsl-infer-depth-textures.h
#pragma once

namespace Slang
{
struct IRModule;
class DiagnosticSink;

/// WGSL's comparison sampling builtins (`textureSampleCompare*`, `textureGatherCompare`) accept
/// only `texture_depth_*` textures, while HLSL compares against ordinary `Texture2D` etc.
/// Retype every texture that reaches a comparison sample, along with the function parameters,
/// local variables and globals it flows through, to its depth (shadow) flavor. This mirrors
/// Tint's SPIR-V reader, which infers depth textures from `Dref` usage. Other uses of such a
/// texture are rewritten for a depth texture (`textureSample`, `textureSampleLevel`,
/// `textureLoad`, `textureGather`), or reported to `sink` when WGSL has no depth form
/// (`textureSampleBias`, `textureSampleGrad`).
///
/// Builtin calls are recognised by the WGSL text of their `__intrinsic_asm` in hlsl.meta.slang,
/// the only form in which they reach this pass.
void inferWGSLDepthTextures(IRModule* module, DiagnosticSink* sink);

} // namespace Slang
