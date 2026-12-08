//TEST:SIMPLE(filecheck=CHECK): -target hlsl -entry computeMain -stage compute

// The members of an HLSL `tbuffer` are found through a transparent `TextureBuffer<S>` variable. Name
// lookup may skip it when `S` cannot provide the name; members of `S` and members of its extensions
// must still be found.

tbuffer TB
{
    uint t;
};

extension SLANG_ParameterGroup_TB
{
    property uint tPlusOne
    {
        get { return t + 1; }
    }
}

RWStructuredBuffer<uint> output;

uint helper()
{
    return t;
}

[numthreads(1, 1, 1)]
void computeMain()
{
    // CHECK: computeMain
    output[0] = helper() + tPlusOne;
}
