// An initializer on a groupshared variable is ignored with a warning in HLSL (DXC/FXC behaviour).
//TEST:SIMPLE(filecheck=WARN): -target spirv -stage compute -entry main
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry main

// WARN: warning
// WGSL: var<workgroup> batchSumCount
// WGSL-NOT: batchSumCount{{[_0-9]*}} = 0
// TINT: OpEntryPoint
groupshared uint batchSumCount = 0u;
RWStructuredBuffer<uint> outBuf;

[numthreads(64, 1, 1)]
void main(uint tid : SV_GroupIndex)
{
    GroupMemoryBarrierWithGroupSync();
    outBuf[tid] = batchSumCount + tid;
}
