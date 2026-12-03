// Interlocked* on struct fields (including `uint bins[4]` array fields, nested structs and
// groupshared struct members) makes those fields atomic<u32>; ordinary whole-struct and per-field
// accesses of the same buffer are split per field.
//TEST:SIMPLE(filecheck=KVP): -target wgsl -stage compute -entry kvpMain
//TEST:SIMPLE(filecheck=NEST): -target wgsl -stage compute -entry nestedMain
//TEST:SIMPLE(filecheck=SHARED): -target wgsl -stage compute -entry sharedMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry kvpMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry nestedMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry sharedMain

// TINT: OpEntryPoint

struct Kvp
{
    float sortKey;
    uint index;
};

RWStructuredBuffer<Kvp> kvpBuffer;

// KVP: atomic<u32>
// KVP: atomicAdd(&(
// KVP: atomicLoad(&(
[numthreads(32, 1, 1)]
void kvpMain(uint tid : SV_DispatchThreadID)
{
    uint old;
    InterlockedAdd(kvpBuffer[tid & 3].index, 1, old);
    Kvp k;
    k.sortKey = (float)old;
    k.index = tid;
    kvpBuffer[8 + tid] = k;
    Kvp r = kvpBuffer[tid & 3];
    kvpBuffer[16 + tid].sortKey = r.sortKey + (float)r.index;
}

struct Inner { uint count; float weight; };
struct Outer { Inner inner; uint bins[4]; float x; };
RWStructuredBuffer<Outer> outerBuffer;

// NEST: count_{{[0-9]+}} : atomic<u32>
// NEST: bins_{{[0-9]+}} : array<atomic<u32>, i32(4)>
// NEST: atomicAdd(&(
// NEST: atomicAdd(&(
[numthreads(32, 1, 1)]
void nestedMain(uint tid : SV_DispatchThreadID)
{
    InterlockedAdd(outerBuffer[0].inner.count, 1);
    InterlockedAdd(outerBuffer[0].bins[tid & 3], 1);
    outerBuffer[1].x = outerBuffer[0].inner.weight + (float)outerBuffer[0].bins[1];
}

struct Shared { uint total; uint hist[4]; };
groupshared Shared gs;
RWStructuredBuffer<uint> outBuf;

// SHARED: var<workgroup> gs_{{[0-9]+}} : Shared_atomic_{{[0-9]+}}
// SHARED: atomicAdd(&(
[numthreads(32, 1, 1)]
void sharedMain(uint tid : SV_GroupIndex)
{
    if (tid == 0) { gs.total = 0; gs.hist[0] = 0; gs.hist[1] = 0; gs.hist[2] = 0; gs.hist[3] = 0; }
    GroupMemoryBarrierWithGroupSync();
    InterlockedAdd(gs.total, 1);
    InterlockedAdd(gs.hist[tid & 3], 1);
    GroupMemoryBarrierWithGroupSync();
    outBuf[tid] = gs.total + gs.hist[tid & 3];
}
