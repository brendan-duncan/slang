// A column-major cbuffer matrix gives the same mul()/row-access results as the CPU reference
// (guards against a wrong transpose in the native-matrix lowering).
//TEST:COMPARE_COMPUTE(targets=vk+wgpu, filecheck-buffer=CHECK): -output-using-type -xslang -matrix-layout-column-major

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

//TEST_INPUT:cbuffer(data=[1.0 2.0 3.0 4.0  5.0 6.0 7.0 8.0  9.0 10.0 11.0 12.0  13.0 14.0 15.0 16.0]):name=cb
cbuffer cb
{
    float4x4 M;
};

[numthreads(1, 1, 1)]
void computeMain()
{
    float4 v = float4(1, 0, 0, 0);
    float4 a = mul(M, v);
    float4 b = mul(v, M);
    float4 r = M[2];
    outputBuffer[0] = a.x;
    outputBuffer[1] = a.y;
    outputBuffer[2] = a.z;
    outputBuffer[3] = a.w;
    outputBuffer[4] = b.x;
    outputBuffer[5] = b.y;
    outputBuffer[6] = b.z;
    outputBuffer[7] = b.w;
    outputBuffer[8] = r.x;
    outputBuffer[9] = r.w;
    outputBuffer[10] = M._m12;
    outputBuffer[11] = M[3][1];
    // CHECK: type: float
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 2.0
    // CHECK-NEXT: 3.0
    // CHECK-NEXT: 4.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 5.0
    // CHECK-NEXT: 9.0
    // CHECK-NEXT: 13.0
    // CHECK-NEXT: 3.0
    // CHECK-NEXT: 15.0
    // CHECK-NEXT: 10.0
    // CHECK-NEXT: 8.0
}
