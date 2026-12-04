// A field of a local struct that is stored before a branch and tested after it is known after the
// branch joins, so the dead branch and the buffer used only there are removed. The struct `var`
// is split into one `var` per field before SSA construction, because a struct written one field
// at a time cannot be promoted whole. `alive` is never cleared, so `deadList` is unused.
// The split is only done for WGSL (see `shouldSplitStructVars`); the HLSL run guards that.
// Nested structs are split in turn, and a field whose address is passed to a function keeps
// working.

//TEST:SIMPLE(filecheck=CHECK): -target wgsl -entry computeMain -stage compute
//TEST:SIMPLE(filecheck=HLSL): -target hlsl -entry computeMain -stage compute
//TEST:COMPARE_COMPUTE(targets=wgpu, filecheck-buffer=EXEC): -output-using-type

//TEST_INPUT:ubuffer(data=[3 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;
//TEST_INPUT:ubuffer(data=[0 0], stride=4):out,name=deadList
RWStructuredBuffer<int> deadList;

struct Inner
{
    int count;
    bool alive;
};

struct Attributes
{
    int value;
    Inner inner;
    bool alive;
};

[noinline]
void bump(inout int v, int by)
{
    v += by;
}

[numthreads(1, 1, 1)]
void computeMain(uint3 id: SV_DispatchThreadID)
{
    Attributes a = (Attributes)0;
    a.value = outputBuffer[0];
    a.inner.alive = true;
    a.alive = true;
    if (id.x == 0)
        bump(a.value, 4);
    a.inner.count = a.value * 2;
    outputBuffer[1] = a.value;
    outputBuffer[2] = a.inner.count;
    if (!a.alive || !a.inner.alive)
        deadList[0] = a.value;
}

// CHECK-NOT: deadList
// CHECK: bump

// HLSL: deadList

// EXEC: type: int32_t
// EXEC-NEXT: 3
// EXEC-NEXT: 7
// EXEC-NEXT: 14
// EXEC-NEXT: 0
