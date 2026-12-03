// -wgsl-minify removes whitespace without fusing tokens: a - -b, <=, templates closing, numeric
// literals and nested arrays stay valid. Tint is the oracle.
//TEST:SIMPLE(filecheck=MIN): -target wgsl -stage compute -entry computeMain -wgsl-minify
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain -wgsl-minify

// TINT: OpEntryPoint

[[vk::binding(0, 0)]] RWStructuredBuffer<float> outBuf;
[[vk::binding(1, 0)]] RWStructuredBuffer<int> inBuf;

// MIN-NOT: --
// MIN-NOT: -=
// MIN: fn computeMain(
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    int a = inBuf[0];
    int b = inBuf[1];
    int c = a - -b;
    int d = a - (-b);
    float x = outBuf[0];
    float y = outBuf[1] / -x;
    bool le = a <= b;
    bool lt = a < -b;
    float arr[2][2] = { { 1.0e-3, 2.5 }, { x, -y } };
    float2x2 m = float2x2(1.0, 2.0, 3.0, 4.0);
    float e = 1e-5 - -1e+5;
    outBuf[2] = (float)(c + d) + arr[1][1] + m[0][1] + e + (le ? 1.0 : 0.0) + (lt ? 2.0 : 0.0);
}
