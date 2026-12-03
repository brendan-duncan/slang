// asfloat() of an integer constant with a NaN/Inf bit pattern (scalar or vector) must not be
// emitted as a WGSL const-expression bitcast of a literal (Tint rejects non-finite constants).
// It becomes _slang_getNan()/_slang_getInfinity() or a runtime form.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage vertex -entry vertMain
//TEST:SIMPLE(filecheck=INL): -target wgsl -stage vertex -entry vertMain -inline-all-functions
//TEST:SIMPLE(filecheck=FRAG): -target wgsl -stage fragment -entry fragMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vertMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage vertex -entry vertMain -inline-all-functions
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry fragMain

// TINT: OpEntryPoint

// WGSL-NOT: bitcast<f32>(u32(4294967295))
// WGSL-NOT: bitcast<f32>(u32(2139095040))
// WGSL-NOT: bitcast<f32>(u32(4286578688))
// WGSL-NOT: bitcast<vec4<f32>>(vec4<u32>(
// INL-NOT: bitcast<f32>(u32(4294967295))
// INL-NOT: bitcast<vec4<f32>>(vec4<u32>(
// INL: _slang_getNan
// INL: _slang_getInfinity
// INL: vec4<f32>(_slang_getNan(), _slang_getInfinity(true), _slang_getInfinity(false), 1.0f)
// INL: vec4<f32>(_slang_getNan(), _slang_getInfinity(true), _slang_getInfinity(false), _slang_getNan())
float4 vertMain(float3 p : POSITION, uint kill : TEXCOORD0) : SV_Position
{
    if (kill != 0)
        return float4(asfloat(0xFFFFFFFF), asfloat(0x7F800000), asfloat(0xFF800000), 1);
    if (kill == 2)
        return asfloat(uint4(0xFFFFFFFF, 0x7F800000, 0xFF800000, 0x7FC00000));
    return float4(p, 1);
}

cbuffer C { float a; };

// FRAG-NOT: bitcast<f32>(u32(4294967295))
// FRAG-NOT: bitcast<f32>(u32(4294967295u))
float4 fragMain() : SV_Target
{
    float nan = asfloat(0xFFFFFFFFu);
    float inf = asfloat(0x7F800000u);
    float3 killPos = float3(asfloat((uint)-1), a, 0);
    return float4(nan, inf, killPos.x, a);
}
