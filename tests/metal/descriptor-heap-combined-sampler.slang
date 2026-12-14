// A single `ResourceDescriptorHeap` index cannot build a combined texture-sampler on Metal: the
// texture and the sampler live in different heaps. The error is reported at the indexing site.

//TEST:SIMPLE(filecheck=CHECK,exit-code=2): -target metal -stage compute -entry computeMain

RWStructuredBuffer<float4> outputBuffer;

[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    // CHECK: error[E41400]
    // CHECK: Cannot initialize a combined texture-sampler from a single ResourceDescriptorHeap index
    Sampler2D combined = ResourceDescriptorHeap[tid.x];
    outputBuffer[0] = combined.SampleLevel(float2(0, 0), 0);
}
