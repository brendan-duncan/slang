// -fvk-use-dx-position-w applies to WGSL: @builtin(position).w is 1/w_clip, so SV_Position.w is
// read as a reciprocal. Without the option it is read raw.
//TEST:SIMPLE(filecheck=DX): -target wgsl -stage fragment -entry main -fvk-use-dx-position-w
//TEST:SIMPLE(filecheck=RAW): -target wgsl -stage fragment -entry main
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage fragment -entry main -fvk-use-dx-position-w

// TINT: OpEntryPoint

// DX: 1.0f / {{.*}}.w
// RAW-NOT: 1.0f /
float4 main(float4 positionCS : SV_Position) : SV_Target
{
    float eyeDepth = positionCS.w;
    return float4(eyeDepth.xxx * 0.01, 1);
}
