// Literals typed half / min16float are retyped to f32 by -min-precision-as-32bit.
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -min-precision-as-32bit -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -min-precision-as-32bit -stage compute -entry computeMain

RWStructuredBuffer<float> outBuf;
StructuredBuffer<half> inBuf;

// WGSL-NOT: f16
// WGSL: 0.5f
// TINT: OpEntryPoint
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    min16float x = 1.0;
    half y = 0.5h;
    outBuf[tid.x] = x * (float)y + (float)inBuf[tid.x];
}
