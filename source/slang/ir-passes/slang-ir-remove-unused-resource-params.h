// slang-ir-remove-unused-resource-params.h
#pragma once

namespace Slang
{
struct IRModule;

/// Removes texture/sampler/buffer parameters that a (non-entry-point) function never reads,
/// together with the matching argument at every call site, until nothing changes.
///
/// After struct-of-resource legalization a method on a resource-bearing struct (Shader Graph's
/// `UnityTexture2D.GetTransformedUV`) receives every resource field as a separate parameter
/// whether it reads it or not. Back ends then disagree about such dead resources: SPIR-V
/// specializes texture parameters into the callee (where an unread one disappears) but passes
/// samplers by value (keeping the global alive), while WGSL keeps both. Removing them first makes
/// every target bind exactly the resources the shader reads.
void removeUnusedResourceParams(IRModule* module);
} // namespace Slang
