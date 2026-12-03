// saturate() on bool / int / uint operands (which DXC promotes to float) compiles on every target
// and gives the expected values.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -output-using-type
//TEST:SIMPLE(filecheck=SPV): -target spirv -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry computeMain
//TEST:SIMPLE(filecheck=HLSL): -target hlsl -stage compute -entry computeMain

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

// SPV: OpEntryPoint
// TINT: OpEntryPoint
// WGSL: @compute
// HLSL: saturate
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    bool t = tid.x == 0;
    bool f = tid.x != 0;
    int i5 = 5 + (int)tid.x;
    int im3 = -3 - (int)tid.x;
    uint u9 = 9u + tid.x;
    int3 iv = int3(-2, 0, 4) + (int)tid.x;
    outputBuffer[0] = saturate(t);
    outputBuffer[1] = saturate(f);
    outputBuffer[2] = saturate(i5);
    outputBuffer[3] = saturate(im3);
    outputBuffer[4] = saturate(u9);
    float3 sv = saturate(iv);
    outputBuffer[5] = sv.x;
    outputBuffer[6] = sv.y;
    outputBuffer[7] = sv.z;
    outputBuffer[8] = saturate(bool2(true, false)).x;
    // CHECK: type: float
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 0.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 0.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 0.0
    // CHECK-NEXT: 0.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 1.0
}
