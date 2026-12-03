// -wgsl-minify: many locals with the same name hint get distinct names (no collisions), a helper
// shared by two entry points is emitted, and the output is Tint-valid for each entry point.
//TEST:SIMPLE(filecheck=A): -target wgsl -stage compute -entry kernelA -wgsl-minify
//TEST:SIMPLE(filecheck=B): -target wgsl -stage compute -entry kernelB -wgsl-minify
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry kernelA -wgsl-minify
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry kernelB -wgsl-minify

// TINT: OpEntryPoint

[[vk::binding(0, 0)]] RWStructuredBuffer<float> outBuf;

float shared_helper(float v) { return v * 3.0 + 1.0; }

// A: fn kernelA(
// B: fn kernelB(
[numthreads(1, 1, 1)]
void kernelA(uint3 tid : SV_DispatchThreadID)
{
    float v = outBuf[0]; float v1 = v + 1; float v2 = v1 * v; float v3 = v2 - v1; float v4 = v3 + v2;
    float v5 = v4 * 2; float v6 = v5 + v; float v7 = v6 - v4; float v8 = v7 * v1; float v9 = v8 + v3;
    outBuf[1] = shared_helper(v9) + v8 + v7 + v6 + v5;
}

[numthreads(1, 1, 1)]
void kernelB(uint3 tid : SV_DispatchThreadID)
{
    outBuf[2] = shared_helper(outBuf[3]);
}
