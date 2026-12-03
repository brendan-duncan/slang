// In the Slang language an out/inout argument that needs an implicit conversion is still an error.
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2):-target spirv -stage compute -entry computeMain

void Measure(out float f) { f = 4.0; }
void Scale(inout double3 c) { c = c * 0.5; }

[numthreads(1, 1, 1)]
void computeMain()
{
    uint n;
    float3 v = float3(1, 2, 3);
    // CHECK: E30047
    Measure(n);
    // CHECK: E30047
    Scale(v);
}
