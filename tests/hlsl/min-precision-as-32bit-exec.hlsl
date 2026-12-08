// -min-precision-as-32bit: 16-bit types hold 32-bit values, so precision and overflow match
// float/int rather than 16 bit.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -Wno-30081 -Xslang -min-precision-as-32bit -output-using-type

//TEST_INPUT:ubuffer(data=[70000 70000 70000], stride=4):name=inputBuffer
RWStructuredBuffer<int> inputBuffer;

//TEST_INPUT:ubuffer(data=[0 0 0 0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

float pick(half x) { return 1; }
float pick(float x) { return 2; }

[numthreads(1, 1, 1)]
void computeMain()
{
    float big = (float)inputBuffer[0] + 0.25;    // 70000.25: not representable in fp16
    half f = (half)big;
    int16_t i = (int16_t)inputBuffer[0];       // overflows 16 bit
    uint16_t u = (uint16_t)inputBuffer[1];
    int16_t m = (int16_t)inputBuffer[2];
    half k = (half)big;
    outputBuffer[0] = f == big ? 1.0 : 0.0;
    outputBuffer[1] = (float)i;
    outputBuffer[2] = (float)u;
    outputBuffer[3] = (float)m;
    outputBuffer[4] = k;
    outputBuffer[5] = pick(f);
    outputBuffer[6] = pick(1.0f);
    // CHECK: 1.0
    // CHECK-NEXT: 70000.0
    // CHECK-NEXT: 70000.0
    // CHECK-NEXT: 70000.0
    // CHECK-NEXT: 70000.25
    // CHECK-NEXT: 1.0
    // CHECK-NEXT: 2.0
}
