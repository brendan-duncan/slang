// HLSL converts a floating-point switch selector to int (truncating toward zero).
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -Wno-30081 -output-using-type

//TEST_INPUT:ubuffer(data=[0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

int pick(float mode)
{
    switch (mode)
    {
    case 0: return 10;
    case 1: return 11;
    case -1: return 99;
    default: return 20;
    }
}

[numthreads(1, 1, 1)]
void computeMain()
{
    outputBuffer[0] = pick(0.0);
    outputBuffer[1] = pick(1.9);
    outputBuffer[2] = pick(-1.5);
    outputBuffer[3] = pick(0.5);
    outputBuffer[4] = pick(7.0);
    // CHECK: 10
    // CHECK-NEXT: 11
    // CHECK-NEXT: 99
    // CHECK-NEXT: 10
    // CHECK-NEXT: 20
}
