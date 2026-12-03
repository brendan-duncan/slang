// An HLSL `static const` global with a non-constant initializer is accepted (DXC behaviour): the
// initializer runs at startup and the variable is effectively `static`.
//TEST:SIMPLE(filecheck=SPV): -target spirv -stage fragment -entry main
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage fragment -entry main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry main

cbuffer Props : register(b0)
{
    float4 spriteProps;
};

static const uint spriteInternal = asuint(spriteProps.x);

// SPV: OpEntryPoint
// WGSL: bitcast<u32>
// TINT: OpEntryPoint
float4 main() : SV_Target
{
    return float4((float)spriteInternal, 0, 0, 1);
}
