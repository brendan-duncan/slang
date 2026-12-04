// removeUnusedGenericParam reports the values it changed so that simplifyIR revisits the functions
// that use them (directly, through a `specialize`, or through a witness table). The output must
// still be fully simplified and correct.

//TEST:SIMPLE(filecheck=CHECK): -target hlsl -entry computeMain -stage compute -line-directive-mode none
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=EXEC): -output-using-type

//TEST_INPUT:ubuffer(data=[3 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

interface IGet
{
    int get();
}

// `U` is unused and is removed.
struct Wrapper<U> : IGet
{
    int value;
    int get() { return value * 2; }
}

int unwrap<U>(Wrapper<U> w)
{
    return w.value;
}

int viaInterface<G : IGet>(G g)
{
    return g.get();
}

[numthreads(1, 1, 1)]
void computeMain()
{
    Wrapper<float> w = { outputBuffer[0] };
    outputBuffer[1] = unwrap(w) + unwrap(w);
    Wrapper<half> h = { outputBuffer[0] };
    outputBuffer[2] = viaInterface(h);
}

// With `U` removed, `Wrapper<float>` and `Wrapper<half>` are one type.
// CHECK: struct Wrapper_0
// CHECK-NOT: struct Wrapper_1
// CHECK: computeMain

// EXEC: type: int32_t
// EXEC-NEXT: 3
// EXEC-NEXT: 6
// EXEC-NEXT: 6
