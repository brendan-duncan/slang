// -inline-all-functions (experimental) force-inlines every non-recursive function into its callers
// before emission.
//TEST:SIMPLE(filecheck=PLAIN): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain -inline-all-functions
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain -inline-all-functions
//TEST:SIMPLE(filecheck=SPV): -target spirv-asm -stage compute -entry computeMain -inline-all-functions
//TEST:SIMPLE(filecheck=HLSL): -target hlsl -stage compute -entry computeMain -inline-all-functions

RWStructuredBuffer<float> outBuf;

[noinline] float leafNoInline(float v) { return v * 3.0 + 1.0; }
float leaf(float v) { return v * 3.0 + 1.0; }
float middle(float v) { return leaf(v) + leaf(v + 1.0) + leafNoInline(v); }

// TINT: OpEntryPoint
// PLAIN: fn leaf_
// WGSL: fn leafNoInline_{{[0-9]+}}
// WGSL-NOT: fn leaf_
// WGSL-NOT: fn middle_
// WGSL: fn computeMain(
// SPV-NOT: OpFunctionCall %float %middle
// SPV-NOT: OpFunctionCall %float %leaf{{ }}
// SPV: OpFunctionCall %float %leafNoInline
// HLSL-NOT: float leaf_
// HLSL-NOT: float middle_
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    outBuf[tid.x] = middle(outBuf[0]);
}
