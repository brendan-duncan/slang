// A pure 32-bit RWByteAddressBuffer used with Interlocked* is array<atomic<u32>>. A buffer that
// also gets a 16-bit Store<half2> cannot be word-atomic and is rejected with E56112 instead of
// producing a racy word rewrite.
//TEST:SIMPLE(filecheck=ATOM): -target wgsl -stage compute -entry atomMain
//TEST:SIMPLE(filecheck=TINT): -target wgsl-spirv-asm -stage compute -entry atomMain
//DIAGNOSTIC_TEST:SIMPLE(filecheck=ERR,exit-code=2): -target wgsl -stage compute -entry halfMain

// TINT: OpEntryPoint

// ATOM: array<atomic<u32>>
// ATOM: atomicAdd(
RWByteAddressBuffer atomBuf;
[numthreads(1, 1, 1)]
void atomMain(uint tid : SV_GroupIndex)
{
    uint o;
    atomBuf.InterlockedAdd(0, 1, o);
    atomBuf.Store(4, o);
}

RWByteAddressBuffer halfBuf;
// ERR: E56112
[numthreads(1, 1, 1)]
void halfMain(uint tid : SV_GroupIndex)
{
    uint o;
    halfBuf.InterlockedAdd(16, 1, o);
    halfBuf.Store<half2>(0, half2(1.0h, 2.0h));
    halfBuf.Store(8, o);
}
