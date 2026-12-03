// Metal: whole-texel swizzle store has no read, partial and shuffled stores read first.
//TEST:SIMPLE(filecheck=WHOLE): -target metal -stage compute -entry whole
//TEST:SIMPLE(filecheck=PART): -target metal -stage compute -entry partial
//TEST:SIMPLE(filecheck=SHUF): -target metal -stage compute -entry shuffled

RWTexture2D<unorm float4> T;

// WHOLE: .write(
// WHOLE-NOT: .read(
[numthreads(4, 4, 1)]
void whole(uint3 id : SV_DispatchThreadID)
{
    T[id.xy].rgba = float4(0.25, 0.5, 0.75, 1.0);
}

// PART: .read(
// PART: .write(
[numthreads(4, 4, 1)]
void partial(uint3 id : SV_DispatchThreadID)
{
    T[id.xy].xy = float2(0.25, 0.5);
}

// SHUF: .read(
// SHUF: .write(
[numthreads(4, 4, 1)]
void shuffled(uint3 id : SV_DispatchThreadID)
{
    T[id.xy].bgra = float4(0.25, 0.5, 0.75, 1.0);
}
