// Interlocked* on one component of an integer vector retypes the vector to array<atomic<T>, N>
// where the layout allows it: 2- and 4-component storage-buffer elements, and any vector in
// workgroup memory. Whole-vector loads, stores and swizzled stores of the retyped vector become
// per-component atomic accesses. A vector field of a struct is never retyped, so a struct with
// an atomic scalar field keeps its vector fields as plain memory.
//TEST:SIMPLE(filecheck=BUF2): -target wgsl -stage compute -entry buffer2Main
//TEST:SIMPLE(filecheck=BUF4): -target wgsl -stage compute -entry buffer4Main
//TEST:SIMPLE(filecheck=SHARED): -target wgsl -stage compute -entry sharedMain
//TEST:SIMPLE(filecheck=FIELD): -target wgsl -stage compute -entry fieldMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry buffer2Main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry buffer4Main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry sharedMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry fieldMain

// TINT: OpEntryPoint

RWStructuredBuffer<uint2> counters2;

// BUF2: array<array<atomic<u32>, 2i>>
// BUF2: atomicAdd(&(
// BUF2: atomicLoad(&(
// BUF2: atomicLoad(&(
// BUF2: atomicStore(&(
// BUF2: atomicStore(&(
[numthreads(32, 1, 1)]
void buffer2Main(uint tid : SV_DispatchThreadID)
{
    InterlockedAdd(counters2[0].y, 1);
    uint2 v = counters2[tid & 3];
    counters2[8 + tid] = v + 1;
}

RWStructuredBuffer<int4> counters4;

// BUF4: array<array<atomic<i32>, 4i>>
// BUF4: atomicMax(&(
[numthreads(32, 1, 1)]
void buffer4Main(uint tid : SV_DispatchThreadID)
{
    InterlockedMax(counters4[0].w, (int)tid);
}

groupshared uint3 gsBounds;
RWStructuredBuffer<uint> outBuf;

// SHARED: var<workgroup> gsBounds_{{[0-9]+}} : array<atomic<u32>, 3i>
// SHARED: atomicStore(&(
// SHARED: atomicStore(&(
// SHARED: atomicMin(&(
// SHARED: atomicLoad(&(
[numthreads(32, 1, 1)]
void sharedMain(uint tid : SV_GroupIndex)
{
    if (tid == 0)
        gsBounds.xz = uint2(0xFFFFFFFF, 0);
    GroupMemoryBarrierWithGroupSync();
    InterlockedMin(gsBounds.x, tid);
    GroupMemoryBarrierWithGroupSync();
    outBuf[tid] = gsBounds.x;
}

struct Cell { uint count; uint2 range; };
RWStructuredBuffer<Cell> cells;

// FIELD: count_{{[0-9]+}} : atomic<u32>
// FIELD: range_{{[0-9]+}} : vec2<u32>
// FIELD: atomicAdd(&(
[numthreads(32, 1, 1)]
void fieldMain(uint tid : SV_DispatchThreadID)
{
    InterlockedAdd(cells[0].count, 1);
    outBuf[tid] = cells[tid & 3].range.x + cells[tid & 3].range.y;
}
