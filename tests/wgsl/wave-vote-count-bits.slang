// WaveActiveAllEqual, WaveActiveCountBits and WavePrefixCountBits have no WGSL built-in of their own;
// they are built from subgroupAll/subgroupBroadcastFirst and subgroupAdd/subgroupExclusiveAdd.
// subgroupBroadcastFirst takes no bool, so a bool is compared as a u32.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain

RWStructuredBuffer<uint> outputBuffer;
RWStructuredBuffer<float3> vectors;

// The bool cases would fail Tint validation if a bool reached subgroupBroadcastFirst.
// WGSL: enable subgroups;
// WGSL-DAG: select(vec2<u32>(0u), vec2<u32>(1u),
// WGSL-DAG: subgroupAll(all({{.*}} == subgroupBroadcastFirst(
// WGSL-DAG: subgroupAll({{[^a]*}} == subgroupBroadcastFirst(
// WGSL-DAG: subgroupAdd(select(0u, 1u,
// WGSL-DAG: subgroupExclusiveAdd(select(0u, 1u,
[numthreads(32, 1, 1)]
void computeMain(uint3 tid: SV_DispatchThreadID)
{
    uint result = 0;
    result |= WaveActiveAllEqual(tid.x / 64) ? 1 : 0;
    result |= WaveActiveAllEqual(vectors[tid.x]) ? 2 : 0;
    result |= WaveActiveAllEqual(tid.x < 16) ? 4 : 0;
    result |= WaveActiveAllEqual(bool2(tid.x < 16, true)) ? 8 : 0;
    result += WaveActiveCountBits(tid.x % 2 == 0) << 8;
    result += WavePrefixCountBits(tid.x % 3 == 0) << 16;
    outputBuffer[tid.x] = result;
}
