// Implicit vector truncation is HLSL-only: in the Slang language it is still an error.
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2):-target spirv -stage compute -entry computeMain

float f1(float4 v)
{
    // CHECK: E30019
    float3 t = v;
    return t.x;
}

float f2(float4 v)
{
    // CHECK: E30019
    float s = v;
    return s;
}

float f3(float3 v)
{
    // CHECK: E30019
    float2 s = v;
    return s.x;
}

float3 take3(float3 v) { return v; }

float f4(float4 v)
{
    // CHECK: E30019
    return take3(v).x;
}

// CHECK: E39999
float2 mixed(float4 a, float2 b) { return a + b; }

[numthreads(1, 1, 1)]
void computeMain() {}
