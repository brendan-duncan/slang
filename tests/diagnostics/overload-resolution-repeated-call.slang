//TEST:SIMPLE(diag=CHECK,exit-code=0): -target hlsl -entry computeMain -stage compute

// Overload resolution reuses its result for calls with the same callee and argument types. A call
// that reuses an earlier result must still report the diagnostics of its own argument conversions.

RWStructuredBuffer<float> output;

[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    double d = double(tid.x);
    float f = float(tid.y);
    output[0] = float(max(d, f));
//CHECK:                     ^ implicit float-to-double conversion
//CHECK:                     ^ implicit float-to-double conversion may cause unexpected performance issues, use explicit cast if intended.
    output[1] = float(max(d, f));
//CHECK:                     ^ implicit float-to-double conversion
//CHECK:                     ^ implicit float-to-double conversion may cause unexpected performance issues, use explicit cast if intended.
}
