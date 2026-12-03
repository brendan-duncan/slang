// Regression test for shader-slang/slang#12173.
// A by-ref (`inout`/`out`) parameter is emitted as `ptr<function, T>`. A global `static`
// lowers to a module-scope `var<private>`, so passing it directly would form a
// `ptr<private, T>` at the call site — an address-space mismatch WGSL rejects. The WGSL
// legalizer must bridge such a module-scope argument through a `function`-space temp and
// write the temp back into the global after the call.

//TEST:SIMPLE(filecheck=CHECK): -target wgsl -stage compute -entry computeMain -warnings-disable 30056

RWStructuredBuffer<uint> output;

static uint4 thenBranchesV = {0, 0, 0, 0};
static uint4 elseBranchesV = {0, 0, 0, 0};
static uint4 outV = {0, 0, 0, 0};

// CHECK: fn incV{{.*}}( {{.*}} : ptr<function, vec4<u32>>)
uint4 incV(inout uint4 v)
{
    v = v + uint4(1U, 0U, 0U, 0U);
    return v;
}

// CHECK: fn setV{{.*}}( {{.*}} : ptr<function, vec4<u32>>)
void setV(out uint4 v)
{
    v = uint4(7U, 0U, 0U, 0U);
}

[numthreads(4, 1, 1)]
void computeMain(uint3 tid : SV_DispatchThreadID)
{
    // Each `inout` global-static arg is bridged through a `function`-space temp
    // (`&(_S...)`, never `&(thenBranchesV_0)` directly). These globals are never read
    // after the call, so the write-back into them is a dead store and is removed.
    // CHECK: incV{{.*}}(&([[T0:_S[0-9]+]]))
    // CHECK: incV{{.*}}(&([[T1:_S[0-9]+]]))
    output[tid.x + 8U] =
        (uint4(tid.x) >= uint4(2U) ? 6767U * incV(thenBranchesV) : 1111U * incV(elseBranchesV)).x;

    // The `out` global-static arg is likewise bridged, and the value written through the
    // temp is forwarded to the later read of `outV`.
    // CHECK: setV{{.*}}(&([[T2:_S[0-9]+]]))
    // CHECK: output{{.*}} = {{.*}}[[T2]]
    setV(outV);
    output[tid.x] = outV.x;
}
