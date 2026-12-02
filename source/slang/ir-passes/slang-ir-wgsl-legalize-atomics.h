// slang-ir-wgsl-legalize-atomics.h
#pragma once

namespace Slang
{
struct IRModule;
class DiagnosticSink;

/// WGSL atomic operations only accept `atomic<T>` memory, while HLSL `Interlocked*` operate on
/// plain `uint`/`int` memory (groupshared variables, structured and byte-address buffers).
/// Retypes every such memory location used by an atomic operation to `atomic<T>` and rewrites
/// its plain loads and stores to `atomicLoad`/`atomicStore`, as Tint's SPIR-V reader does.
void legalizeWGSLAtomics(IRModule* module);
} // namespace Slang
