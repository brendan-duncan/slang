// -inline-all-functions leaves [noinline] functions alone and still inlines generics and
// interface methods. (Recursion is covered by inline-all-functions-recursion.slang.)
//TEST:SIMPLE(filecheck=CHECK): -target spirv-asm -stage compute -entry computeMain -inline-all-functions
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -stage compute -entry computeMain -inline-all-functions

RWStructuredBuffer<float> outBuf;

[noinline] float keepMe(float v) { return v + 1.0; }

interface IScale { float apply(float v); }
struct Doubler : IScale { float apply(float v) { return v * 2.0; } }

float runGeneric<T : IScale>(T t, float v) { return t.apply(v); }

T identity<T>(T x) { return x; }

// CHECK: OpEntryPoint
// CHECK-DAG: OpFunctionCall %float %keepMe
// CHECK-NOT: OpFunctionCall %float %runGeneric
// CHECK-NOT: OpFunctionCall %float %identity
// WGSL: fn keepMe_{{[0-9]+}}
[numthreads(1, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    Doubler d;
    float x = outBuf[0];
    outBuf[1] = keepMe(x) + runGeneric(d, x) + identity(x);
}
