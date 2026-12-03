// Atomics on groupshared memory, structured buffers and byte-address buffers give the right
// values when executed.
//TEST:COMPARE_COMPUTE(targets=vk+wgpu, filecheck-buffer=CHECK): -output-using-type

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<uint> outputBuffer;

//TEST_INPUT:ubuffer(data=[0 0 0 0], stride=4):name=rawBuffer
RWByteAddressBuffer rawBuffer;

groupshared uint counter;
groupshared uint hist[4];

[numthreads(64, 1, 1)]
void computeMain(uint tid : SV_GroupIndex)
{
    if (tid < 4) hist[tid] = 0;
    if (tid == 0) counter = 0;
    GroupMemoryBarrierWithGroupSync();
    uint old;
    InterlockedAdd(counter, 1, old);
    InterlockedAdd(hist[tid & 3], 1);
    InterlockedAdd(outputBuffer[0], 2);
    rawBuffer.InterlockedMax(0, tid);
    rawBuffer.InterlockedAdd(4, 1);
    uint prev;
    InterlockedMin(outputBuffer[3], 0xFFFFFFFFu - tid, prev);
    GroupMemoryBarrierWithGroupSync();
    if (tid == 0)
    {
        outputBuffer[1] = counter;
        outputBuffer[2] = hist[1];
        outputBuffer[4] = rawBuffer.Load(0);
        outputBuffer[5] = rawBuffer.Load(4);
        uint e;
        InterlockedExchange(outputBuffer[6], 77u, e);
        outputBuffer[7] = e + 5u;
    }
    // CHECK: type: uint32_t
    // CHECK-NEXT: 128
    // CHECK-NEXT: 64
    // CHECK-NEXT: 16
    // CHECK-NEXT: 0
    // CHECK-NEXT: 63
    // CHECK-NEXT: 64
    // CHECK-NEXT: 77
    // CHECK-NEXT: 5
}
