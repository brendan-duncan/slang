// With HLSL implicit truncation, an exact overload still wins over a truncating one.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -Wno-30081 -output-using-type

//TEST_INPUT:ubuffer(data=[0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

float f(float x) { return 1; }
float f(float4 x) { return 4; }

float g(float3 x) { return 3; }
float g(float2 x) { return 2; }

float h(float3 x) { return 30; }
float h(double3 x) { return 31; }

[numthreads(1, 1, 1)]
void computeMain()
{
    float4 v = float4(1, 2, 3, 4);
    outputBuffer[0] = f(v);                // exact float4
    outputBuffer[1] = f(v.x);              // exact float
    outputBuffer[2] = g(float3(1, 2, 3));  // exact float3
    outputBuffer[3] = g(float2(1, 2));     // exact float2
    outputBuffer[4] = h(float3(1, 2, 3));  // exact float3
    // CHECK: 4.0
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 3.0
    // CHECK-NEXT: 2.0
    // CHECK-NEXT: 30.0
}
