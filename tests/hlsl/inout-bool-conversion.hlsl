// A float l-value passed to `inout bool` / `out bool`: copy-in float->bool, copy-out bool->float.
//TEST:COMPARE_COMPUTE(targets=cpu, filecheck-buffer=CHECK): -source-language hlsl -Xslang -Wno-30081 -output-using-type

//TEST_INPUT:ubuffer(data=[0 0 0 0], stride=4):out,name=outputBuffer
RWStructuredBuffer<float> outputBuffer;

void Fade(inout bool alive, float t) { alive = alive && t > 0.5; }
void Kill(out bool dead) { dead = true; }

[numthreads(1, 1, 1)]
void computeMain()
{
    float a = 0.5;        // true on copy-in
    Fade(a, 1.0);         // stays alive -> written back as 1.0
    float b = 0.5;
    Fade(b, 0.0);         // killed -> 0.0
    float c = 0.0;        // false on copy-in
    Fade(c, 1.0);
    float d = 7.0;
    Kill(d);
    outputBuffer[0] = a;
    outputBuffer[1] = b;
    outputBuffer[2] = c;
    outputBuffer[3] = d;
    // CHECK: 1.0
    // CHECK-NEXT: 0.0
    // CHECK-NEXT: 0.0
    // CHECK-NEXT: 1.0
}
