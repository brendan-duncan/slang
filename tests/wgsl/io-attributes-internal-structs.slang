// @location/@interpolate appear only on fields of the entry-point input/output structs, not on
// internal structs that reuse the same semantics.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage vertex -entry vert -minimum-slang-optimization
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vert

// TINT: OpEntryPoint

struct Unpacked
{
    float4 pos    : SV_Position;
    float3 normal : TEXCOORD0;
    nointerpolation uint flags : TEXCOORD1;
};

struct Packed
{
    float4 pos : SV_Position;
    float4 packed0 : TEXCOORD0;
};

// WGSL: struct Packed_{{[0-9]+}}
// WGSL: @location(0) packed0_{{[0-9]+}}
// WGSL: struct Unpacked_{{[0-9]+}}
// WGSL-NOT: @location
// WGSL-NOT: @interpolate
// WGSL: @vertex
Packed vert(float3 p : POSITION, float3 n : NORMAL)
{
    Unpacked u;
    u.pos = float4(p, 1);
    u.normal = n;
    u.flags = 3;
    Packed o;
    o.pos = u.pos;
    o.packed0 = float4(u.normal, (float)u.flags);
    return o;
}
