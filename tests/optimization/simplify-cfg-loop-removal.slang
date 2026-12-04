// simplifyCFG removes trivial single-iteration loops and side-effect-free loops after its CFG walk,
// sharing one dominator tree across the loops and ending a sweep after each side-effect-free loop
// removal. This pins that every dead loop is still removed, whatever its nesting or order, and that
// loops whose results are used after them are kept.
// In the codegen tests `deadMark()` emits an invalid identifier, so it must not survive into the
// output.

//TEST:SIMPLE(filecheck=CHECK): -target cpp -entry computeMain -stage compute -line-directive-mode none
//TEST:SIMPLE(filecheck=CHECK): -target hlsl -entry computeMain -stage compute -line-directive-mode none
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=EXEC): -output-using-type

//TEST_INPUT:ubuffer(data=[4 0 0 0 0 0], stride=4):name=inputBuffer
RWStructuredBuffer<int> inputBuffer;

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

#ifdef SLANG_TEST_CPU
int deadMark() { return 0; }
#else
__target_intrinsic(cpp, "DEADMARK")
__target_intrinsic(hlsl, "DEADMARK")
[__readNone]
int deadMark() { return 0; }
#endif

// CHECK-NOT: DEADMARK
// CHECK: = live
// CHECK-NOT: DEADMARK
// CHECK: = sum
// CHECK-NOT: DEADMARK
// CHECK: * {{(int\(2\)|2L)}};
// CHECK-NOT: DEADMARK
// CHECK: = arr
// CHECK-NOT: DEADMARK

[numthreads(1, 1, 1)]
void computeMain()
{
    int n = inputBuffer[0];

    // 1. A side-effect-free loop nested in a loop that runs once.
    int live = 0;
    for (int a = 0; a < 1; a++)
    {
        int dead = 0;
        for (int i = 0; i < n; i++)
            dead += deadMark() + i;
        live = 5;
    }
    outputBuffer[0] = live;

    // 2. A side-effect-free loop with a nested side-effect-free loop.
    int dead2 = 0;
    for (int i = 0; i < n; i++)
    {
        for (int j = 0; j < n; j++)
            dead2 += deadMark() * j;
        dead2 += i;
    }

    // 3. Two sibling side-effect-free loops followed by a loop whose result is used.
    int dead3 = 0;
    for (int i = 0; i < n; i++)
        dead3 += deadMark();
    int dead4 = 1;
    for (int i = 0; i < n; i++)
        dead4 *= deadMark() + 2;
    int sum = 0;
    for (int i = 0; i < n; i++)
        sum += i;
    outputBuffer[1] = sum;

    // 4. Loops with effects visible after them are kept.
    for (int i = 0; i < n; i++)
        outputBuffer[2] += i * 2;
    int arr[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < n; i++)
        arr[i] = i + 1;
    outputBuffer[3] = arr[n - 1];

    // 5. A local array written in a loop but never read afterwards is dead.
    int unread[4];
    for (int i = 0; i < n; i++)
        unread[i] = deadMark();
}

// EXEC: type: int32_t
// EXEC-NEXT: 5
// EXEC-NEXT: 6
// EXEC-NEXT: 12
// EXEC-NEXT: 4
