// The HLSL min-precision typedefs are available in .slang too: they alias 16-bit types by default
// (no option here).
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -output-using-type

//TEST_INPUT:ubuffer(data=[0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

[numthreads(1, 1, 1)]
void computeMain()
{
    outputBuffer[0] = (int)sizeof(min16float);
    outputBuffer[1] = (int)sizeof(min16int);
    outputBuffer[2] = (int)sizeof(min16uint);
    outputBuffer[3] = (int)sizeof(min16float3);
    // CHECK: type: int32_t
    // CHECK-NEXT: 2
    // CHECK-NEXT: 2
    // CHECK-NEXT: 2
    // CHECK-NEXT: 6
}
