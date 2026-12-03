// With -min-precision-as-32bit HLSL min-precision types are 32 bit; min16float and float overloads
// stay distinct, and no f16 appears in the WGSL.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -min-precision-as-32bit -stage fragment -entry main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -min-precision-as-32bit -stage fragment -entry main
//TEST:SIMPLE(filecheck=SPV): -target spirv -min-precision-as-32bit -stage fragment -entry main

min16float3 Safe(min16float3 v) { return v * (min16float)0.5; }
float3 Safe(float3 v) { return v * 2.0; }

// WGSL-NOT: f16
// WGSL: fn Safe_{{[0-9]+}}
// WGSL: fn Safe_{{[0-9]+}}
// WGSL-NOT: f16
// TINT: OpEntryPoint
// SPV: OpEntryPoint
float4 main(float4 p : TEXCOORD0) : SV_Target
{
    min16float3 a = (min16float3)p.xyz;
    return float4(Safe(a) + Safe(p.xyz), 1.0);
}
