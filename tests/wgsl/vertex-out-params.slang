// A vertex entry point returning varyings through two `out` struct parameters gets one return
// struct with unique locations; a vertex that already returns a struct is left alone.
//TEST:SIMPLE(filecheck=OUT): -target wgsl -stage vertex -entry vert
//TEST:SIMPLE(filecheck=RET): -target wgsl -stage vertex -entry vertRet
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vert
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vertRet

// TINT: OpEntryPoint

struct PassVaryings
{
    float4 positionCS : SV_POSITION;
    float4 prev : TEXCOORD0;
};

struct Varyings
{
    float4 uv : TEXCOORD1;
    float3 n : TEXCOORD2;
};

// OUT: @builtin(position)
// OUT: @location(0)
// OUT: @location(1)
// OUT: @location(2)
// OUT: @vertex
// OUT-NOT: ptr<function
void vert(float3 pos : POSITION, out PassVaryings a, out Varyings b)
{
    a.positionCS = float4(pos, 1);
    a.prev = float4(pos, 2);
    b.uv = float4(pos, 3);
    b.n = pos;
}

// RET: @vertex
// RET-NEXT: fn vertRet({{.*}}) -> PassVaryings_{{[0-9]+}}
PassVaryings vertRet(float3 pos : POSITION)
{
    PassVaryings a;
    a.positionCS = float4(pos, 1);
    a.prev = float4(pos, 2);
    return a;
}
