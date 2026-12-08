//TEST:COMPARE_COMPUTE(filecheck-buffer=CHECK): -cpu -output-using-type
//TEST:COMPARE_COMPUTE(filecheck-buffer=CHECK): -vk -output-using-type
//TEST:COMPARE_COMPUTE(filecheck-buffer=CHECK): -wgpu -output-using-type

// The members of an HLSL `cbuffer` are found through a transparent variable whose type wraps a struct
// generated from the block. Name lookup may skip such a variable when the struct cannot provide the
// name. This test covers names that must still be found through the cbuffer (directly or through an
// extension of its struct), names that must be found past the cbuffers, and names the cbuffer members
// must not hide.

//TEST_INPUT:cbuffer(data=[3 5 0 0]):name=CB_A
cbuffer CB_A
{
    uint a;
    uint a2;
};

//TEST_INPUT:cbuffer(data=[7 0 0 0]):name=CB_B
cbuffer CB_B
{
    uint b;
};

// A member that is not declared in the block, only in an extension of its generated struct.
extension SLANG_ParameterGroup_CB_A
{
    property uint aDoubled
    {
        get { return a * 2; }
    }
}

//TEST_INPUT:ubuffer(data=[0 0 0 0 0], stride=4):out,name=output
RWStructuredBuffer<uint> output;

// Declared after the cbuffers: lookup must continue past them to find it.
uint sumMembers()
{
    return a + a2 + b;
}

uint shadowed()
{
    // The local hides the cbuffer member of the same name.
    uint a = 100;
    return a + b;
}

[numthreads(1, 1, 1)]
void computeMain()
{
    // CHECK: 15
    output[0] = sumMembers();
    // CHECK: 107
    output[1] = shadowed();
    // CHECK: 6
    output[2] = aDoubled;
    // CHECK: 3
    output[3] = a;
    // CHECK: 7
    output[4] = b;
}
