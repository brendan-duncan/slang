// After its first iteration, simplifyIR only revisits functions that changed or that are affected by
// a module-level change. These cases need a function to be revisited because of a change outside
// it: a callee that becomes free of side effects only after its own body was simplified, which
// makes the calls to it removable in callers that were already at a fixed point.
// This is an end-to-end guard: the compiler runs simplifyIR several times, and each run starts by
// visiting every function, so a revisit missed inside one run can be hidden by a later run.
// In the codegen tests `deadMark()` emits an invalid identifier, so it must not survive into the
// output.

//TEST:SIMPLE(filecheck=CHECK): -target cpp -entry computeMain -stage compute -line-directive-mode none
//TEST:SIMPLE(filecheck=CHECK): -target hlsl -entry computeMain -stage compute -line-directive-mode none
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=EXEC): -output-using-type

//TEST_INPUT:ubuffer(data=[3 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

#ifdef SLANG_TEST_CPU
int deadMark() { return 0; }
#else
__target_intrinsic(cpp, "DEADMARK")
__target_intrinsic(hlsl, "DEADMARK")
[__readNone]
int deadMark() { return 0; }
#endif

static const bool kNever = false;

int leaf(int x);
int middle(int x);

// Callers are defined before their callees, so they are simplified before the callees in each
// iteration.
[noinline]
int caller(int x)
{
    int unused = middle(x);
    return x + 1;
}

[noinline]
int middle(int x)
{
    return leaf(x) + deadMark();
}

// Writes memory until the constant-false branch is folded, so it only becomes free of side effects
// after its own simplification.
[noinline]
int leaf(int x)
{
    if (kNever)
        outputBuffer[3] = 99;
    int t = 0;
    for (int i = 0; i < 4; i++)
        t += x;
    return t + deadMark();
}

// A callee that keeps its side effect: the call stays.
[noinline]
int writer(int x)
{
    outputBuffer[2] = x * 10;
    return x;
}

[numthreads(1, 1, 1)]
void computeMain()
{
    int x = outputBuffer[0];
    outputBuffer[1] = caller(x);
    int kept = writer(x);
}

// CHECK-NOT: DEADMARK
// CHECK-NOT: leaf
// CHECK-NOT: middle
// CHECK: writer

// EXEC: type: int32_t
// EXEC-NEXT: 3
// EXEC-NEXT: 4
// EXEC-NEXT: 30
// EXEC-NEXT: 0
