// slang-ir-wgsl-infer-storage-texture-access.h
#pragma once

namespace Slang
{
struct IRModule;

/// HLSL `RWTexture*` is read_write, but WGSL allows read_write storage textures only for a few
/// formats (r32float/r32sint/r32uint, plus rgba8/16/32 variants under an extension). Retype every
/// read_write storage texture that is never read (only stored to or queried) to write-only access,
/// and mark one that is never written read-only (emitted as `texture_storage_*<fmt, read>`).
void inferWGSLStorageTextureAccess(IRModule* module);

} // namespace Slang
