//TEST:SIMPLE(filecheck=COMPACT): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=VERBOSE): -target wgsl -stage compute -entry computeMain -disable-wgsl-compact-syntax

// WGSL is written with suffixed integer literals, fewer parentheses and without identity swizzles
// unless -disable-wgsl-compact-syntax asks for the longer forms.

RWStructuredBuffer<uint> outputU;
RWStructuredBuffer<int> outputI;
RWStructuredBuffer<float4> outputV;

[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    // COMPACT: = 7u;
    // VERBOSE: = u32(7);
    outputU[tid.x] = 7u;
    // COMPACT: = 9i;
    // VERBOSE: = i32(9);
    outputI[tid.x] = 9;
    float4 v = outputV[tid.x + 1];
    // COMPACT-NOT: .xyzw
    // VERBOSE: .xyzw
    outputV[tid.x] = v.xyzw;
}
