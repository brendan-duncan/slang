// 64-bit and float atomics are not available on WGSL: a clean error (E55221), not invalid WGSL.
//TEST:SIMPLE(filecheck=CHECK,exit-code=2): -target wgsl -stage compute -entry int64Main
//TEST:SIMPLE(filecheck=CHECK,exit-code=2): -target wgsl -stage compute -entry floatMain

RWStructuredBuffer<int64_t> i64Buf;
RWStructuredBuffer<float> fBuf;

// CHECK: error[E55221]: atomic operation on an unsupported type
[numthreads(1, 1, 1)]
void int64Main()
{
    int64_t o;
    InterlockedAdd(i64Buf[0], (int64_t)1, o);
}

[numthreads(1, 1, 1)]
void floatMain()
{
    float o;
    InterlockedAdd(fBuf[0], 1.0f, o);
}
