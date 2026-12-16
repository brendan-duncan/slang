//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=HLSL): -target hlsl -stage compute -entry computeMain

// An exported struct that has only static methods (as a link-time `export struct` that fills an
// `extern struct`) has no fields. WGSL has no linking and rejects an empty struct, so an unused
// exported type is not emitted there. HLSL keeps it.

interface IMeta { static uint objectToWorld(); }

export struct Meta : IMeta
{
    static uint objectToWorld() { return 7u; }
};

RWStructuredBuffer<uint> outputBuffer;

[shader("compute")]
[numthreads(1, 1, 1)]
void computeMain(uint3 id : SV_DispatchThreadID)
{
    outputBuffer[id.x] = Meta.objectToWorld();
}

// WGSL-NOT: struct Meta
// WGSL: fn computeMain
// HLSL: struct Meta
