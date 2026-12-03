// Results are identical with and without -inline-all-functions.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -output-using-type
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -output-using-type -Xslang -inline-all-functions

//TEST_INPUT:ubuffer(data=[0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

float Remap(float x, float a, float b) { return saturate((x - a) / (b - a)); }
float3 Fog(float3 c, float d) { return lerp(c, float3(0.5, 0.6, 0.7), Remap(d, 10.0, 100.0)); }
[noinline] float Keep(float v) { return v * 2.0; }

[numthreads(1, 1, 1)]
void computeMain()
{
    float3 f = Fog(float3(1, 1, 1), 55.0);
    outputBuffer[0] = f.x;
    outputBuffer[1] = Keep(f.y);
    outputBuffer[2] = Remap(200.0, 10.0, 100.0);
    // CHECK: type: float
    // CHECK-NEXT: 0.75
    // CHECK-NEXT: 1.6
    // CHECK-NEXT: 1.0
}
