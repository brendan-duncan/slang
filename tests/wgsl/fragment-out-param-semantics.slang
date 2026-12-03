// Fragment outputs declared as `out` parameters carry their SV_Target/SV_Depth semantics.
//TEST:SIMPLE(filecheck=TWO): -target wgsl -stage fragment -entry two
//TEST:SIMPLE(filecheck=MIX): -target wgsl -stage fragment -entry mix
//TEST:SIMPLE(filecheck=DEPTH): -target wgsl -stage fragment -entry withDepth
//TEST:SIMPLE(filecheck=STRUCT): -target wgsl -stage fragment -entry structOut
//TEST:SIMPLE(filecheck=SPV): -target wgsl-spirv-asm -stage fragment -entry two
//TEST:SIMPLE(filecheck=SPV): -target wgsl-spirv-asm -stage fragment -entry mix
//TEST:SIMPLE(filecheck=SPV): -target wgsl-spirv-asm -stage fragment -entry withDepth
//TEST:SIMPLE(filecheck=SPV): -target wgsl-spirv-asm -stage fragment -entry structOut

// SPV: OpEntryPoint

float4 Shade(float2 uv) { return float4(uv, 0, 1); }

// TWO: @location(0) {{[a-zA-Z_0-9]+}} : vec4<f32>
// TWO: @location(1) {{[a-zA-Z_0-9]+}} : vec4<f32>
void two(float2 uv : TEXCOORD0, out float4 outColor : SV_Target0, out float4 outNormal : SV_Target1)
{
    outColor = Shade(uv);
    outNormal = float4(0.5, 0.5, 1, 0);
}

// MIX: @location(0)
// MIX: @location(1)
float4 mix(float2 uv : TEXCOORD0, out float4 second : SV_Target1) : SV_Target0
{
    second = float4(1, 0, 0, 1);
    return Shade(uv);
}

// DEPTH: @location(0)
// DEPTH: @builtin(frag_depth) {{[a-zA-Z_0-9]+}} : f32
void withDepth(float2 uv : TEXCOORD0, out float4 c : SV_Target0, out float depth : SV_Depth)
{
    c = Shade(uv);
    depth = uv.x;
}

struct Outs
{
    float4 a : SV_Target0;
    float4 b : SV_Target1;
};

// STRUCT: @location(0)
// STRUCT: @location(1)
void structOut(float2 uv : TEXCOORD0, out Outs o)
{
    o.a = Shade(uv);
    o.b = float4(0, 1, 0, 1);
}
