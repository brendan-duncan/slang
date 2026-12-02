// slang-ir-wgsl-infer-depth-textures.h
#pragma once

namespace Slang
{
struct IRModule;

/// WGSL's comparison sampling builtins (`textureSampleCompare*`, `textureGatherCompare`) accept
/// only `texture_depth_*` textures, while HLSL compares against ordinary `Texture2D` etc.
/// Retype every texture that reaches a comparison sample, along with the function parameters,
/// local variables and globals it flows through, to its depth (shadow) flavor. This mirrors
/// Tint's SPIR-V reader, which infers depth textures from `Dref` usage.
void inferWGSLDepthTextures(IRModule* module);

} // namespace Slang
