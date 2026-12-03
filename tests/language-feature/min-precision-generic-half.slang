// With -min-precision-as-32bit, half (and min16float) is the same type as float, so generic
// `T is half` / `T is float` tests fold consistently: both half and float take the float branch.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -output-using-type -Xslang -min-precision-as-32bit

//TEST_INPUT:ubuffer(data=[0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

int kind<T>()
{
    if (T is half)
        return 1;
    if (T is float)
        return 2;
    return 0;
}

[numthreads(1, 1, 1)]
void computeMain()
{
    outputBuffer[0] = kind<half>();
    outputBuffer[1] = kind<float>();
    outputBuffer[2] = kind<int>();
    outputBuffer[3] = kind<min16float>();
    // CHECK: type: int32_t
    // CHECK-NEXT: 2
    // CHECK-NEXT: 2
    // CHECK-NEXT: 0
    // CHECK-NEXT: 2
}
