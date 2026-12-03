// 32-bit Interlocked* on groupshared, RWStructuredBuffer and RWByteAddressBuffer for WGSL: storage
// is retyped to atomic<u32>, plain loads/stores of it become atomicLoad/atomicStore, and
// RWByteAddressBuffer Load/Store (single and vector) are split per word with the real stored value.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry main
//TEST:SIMPLE(filecheck=BAB): -target wgsl -stage compute -entry babMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry babMain
//TEST:SIMPLE(filecheck=OPS): -target wgsl -stage compute -entry opsMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry opsMain

// TINT: OpEntryPoint

groupshared uint counter;
RWStructuredBuffer<uint> sbuf;
RWByteAddressBuffer bab;
RWByteAddressBuffer bab2;
RWStructuredBuffer<int> ibuf;

// WGSL-DAG: var<workgroup> counter_{{[0-9]+}} : atomic<u32>;
// WGSL-DAG: array<atomic<u32>>
// WGSL: atomicStore(&(counter_{{[0-9]+}}), u32(0))
// WGSL: atomicAdd(&(counter_{{[0-9]+}}
// WGSL: atomicAdd(&(sbuf_{{[0-9]+}}
// WGSL: atomicMax(&(bab_{{[0-9]+}}
// WGSL: atomicCompareExchangeWeak(
// WGSL: atomicLoad(&(counter_{{[0-9]+}})
[numthreads(64, 1, 1)]
void main(uint tid : SV_GroupIndex)
{
    if (tid == 0) counter = 0;
    GroupMemoryBarrierWithGroupSync();
    uint old;
    InterlockedAdd(counter, 1, old);
    InterlockedAdd(sbuf[tid & 7], old);
    bab.InterlockedMax(4 * (tid & 3), tid);
    uint prev;
    InterlockedCompareExchange(sbuf[8], 0u, tid, prev);
    GroupMemoryBarrierWithGroupSync();
    sbuf[16 + tid % 16] = counter + sbuf[tid & 7] + bab.Load(0);
}

// Multi-word Load/Store are split per word; the stored values are the real values.
// BAB: atomicStore(&(bab2_{{[0-9]+}}[{{.*}}]), u32(11))
// BAB: atomicStore(&(bab2_{{[0-9]+}}[{{.*}}]), u32(12))
// BAB: atomicStore(&(bab2_{{[0-9]+}}[{{.*}}]), u32(13))
// BAB: atomicStore(&(bab2_{{[0-9]+}}[{{.*}}]), u32(14))
// BAB: atomicAdd(&(bab2_{{[0-9]+}}
// BAB: atomicLoad(&(bab2_{{[0-9]+}}
[numthreads(1, 1, 1)]
void babMain(uint tid : SV_GroupIndex)
{
    bab2.Store4(0, uint4(11, 12, 13, 14));
    uint old;
    bab2.InterlockedAdd(32, 1, old);
    uint4 v = bab2.Load4(0);
    sbuf[0] = v.x + v.w + old;
}

// OPS-DAG: atomicAdd(
// OPS-DAG: atomicAnd(
// OPS-DAG: atomicOr(
// OPS-DAG: atomicXor(
// OPS-DAG: atomicMin(
// OPS-DAG: atomicMax(
// OPS-DAG: atomicExchange(
// OPS-DAG: atomicCompareExchangeWeak(
[numthreads(1, 1, 1)]
void opsMain(uint tid : SV_GroupIndex)
{
    uint o;
    InterlockedAdd(sbuf[0], 1u);
    InterlockedAnd(sbuf[1], 3u);
    InterlockedOr(sbuf[2], 4u);
    InterlockedXor(sbuf[3], 5u, o);
    InterlockedMin(ibuf[0], -1);
    int oi;
    InterlockedMax(ibuf[1], 7, oi);
    InterlockedExchange(sbuf[4], 9u, o);
    InterlockedCompareStore(sbuf[5], 1u, 2u);
    InterlockedCompareExchange(sbuf[6], 1u, 2u, o);
}
