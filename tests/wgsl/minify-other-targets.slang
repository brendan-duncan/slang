// -wgsl-minify only affects WGSL output: other targets are unchanged.
//TEST:SIMPLE(filecheck=SPV): -target spirv-asm -stage compute -entry computeMain -wgsl-minify
//TEST:SIMPLE(filecheck=HLSL): -target hlsl -stage compute -entry computeMain -wgsl-minify
//TEST:SIMPLE(filecheck=MTL): -target metal -stage compute -entry computeMain -wgsl-minify
//TEST:SIMPLE(filecheck=GLSL): -target glsl -stage compute -entry computeMain -wgsl-minify

RWStructuredBuffer<float> outBuf;

float someLongHelperName(float v) { return v * 3.0 + 1.0; }

// SPV: OpEntryPoint
// SPV: someLongHelperName
// HLSL: someLongHelperName
// MTL: someLongHelperName
// GLSL: someLongHelperName
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    outBuf[tid.x] = someLongHelperName(outBuf[0]);
}
