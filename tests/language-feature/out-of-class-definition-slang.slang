// In the Slang language, qualified names in declarations and expressions parse as before.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -output-using-type

//TEST_INPUT:ubuffer(data=[0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<int> outputBuffer;

namespace a { static const int b = 5; struct X { int v; }; struct Y { X x; }; }

[numthreads(1, 1, 1)]
void computeMain()
{
    int x = a::b;
    a::X xx;
    xx.v = 3;
    a::Y y;
    y.x = xx;
    outputBuffer[0] = x;
    outputBuffer[1] = y.x.v;
    outputBuffer[2] = a::b + xx.v;
    // CHECK: type: int32_t
    // CHECK-NEXT: 5
    // CHECK-NEXT: 3
    // CHECK-NEXT: 8
}
