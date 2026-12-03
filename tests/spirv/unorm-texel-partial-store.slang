// Swizzled stores into a `unorm float4` texel must not build a vector of unorm vectors, a
// whole-texel swizzle store is a plain image write with no preceding read, and a partial store
// still reads the texel first.
//TEST:SIMPLE(filecheck=SPV): -target spirv -stage compute -entry whole
//TEST:SIMPLE(filecheck=PART): -target spirv -stage compute -entry partial
//TEST:SIMPLE(filecheck=SHUF): -target spirv -stage compute -entry shuffled

RWTexture2D<unorm float4> T;

// SPV: OpImageWrite
// SPV-NOT: OpImageRead
[numthreads(4, 4, 1)]
void whole(uint3 id : SV_DispatchThreadID)
{
    T[id.xy].rgba = float4(0.25, 0.5, 0.75, 1.0);
}

// PART: OpImageRead
// PART: OpImageWrite
[numthreads(4, 4, 1)]
void partial(uint3 id : SV_DispatchThreadID)
{
    T[id.xy].xy = float2(0.25, 0.5);
}

// SHUF: OpImageRead
// SHUF: OpImageWrite
[numthreads(4, 4, 1)]
void shuffled(uint3 id : SV_DispatchThreadID)
{
    T[id.xy].bgra = float4(0.25, 0.5, 0.75, 1.0);
}
