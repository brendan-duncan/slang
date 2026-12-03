// `T is float` must hold for `unorm float` (the type-equality fold ignores unorm/snorm).
//TEST:COMPARE_COMPUTE(targets=cpu+vk, filecheck-buffer=CHECK): -output-using-type

//TEST_INPUT:ubuffer(data=[0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

int isFloat<T>()
{
    if (T is float)
        return 1;
    return 0;
}

[numthreads(1, 1, 1)]
void computeMain()
{
    outputBuffer[0] = isFloat<unorm float>();
    outputBuffer[1] = isFloat<snorm float>();
    outputBuffer[2] = isFloat<float>();
    outputBuffer[3] = isFloat<int>();
    // CHECK: 1
    // CHECK-NEXT: 1
    // CHECK-NEXT: 1
    // CHECK-NEXT: 0
}
