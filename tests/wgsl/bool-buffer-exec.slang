// bool members of structured buffers round-trip through u32 storage on WGSL and Vulkan.
//TEST:COMPARE_COMPUTE(targets=vk+wgpu, filecheck-buffer=CHECK): -output-using-type

struct S { bool a; bool b; uint c; };

//TEST_INPUT:ubuffer(data=[1 0 7 0 1 9], stride=4):name=sb
RWStructuredBuffer<S> sb;

//TEST_INPUT:ubuffer(data=[0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<uint> outputBuffer;

[numthreads(1, 1, 1)]
void computeMain()
{
    S s0 = sb[0];
    S s1 = sb[1];
    outputBuffer[0] = s0.a ? 1u : 0u;
    outputBuffer[1] = s0.b ? 1u : 0u;
    outputBuffer[2] = s1.a ? 10u : 0u;
    s0.b = !s0.b;
    sb[0] = s0;
    outputBuffer[3] = sb[0].b ? 100u : 0u;
    // CHECK: type: uint32_t
    // CHECK-NEXT: 1
    // CHECK-NEXT: 0
    // CHECK-NEXT: 0
    // CHECK-NEXT: 100
}
