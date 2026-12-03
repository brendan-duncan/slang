// -inline-all-functions does not break recursion detection: direct and mutual recursion are
// still diagnosed (E55201) instead of looping or being silently inlined.
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2): -target wgsl -stage compute -entry directMain -inline-all-functions
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2): -target wgsl -stage compute -entry mutualMain -inline-all-functions
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2): -target spirv -stage compute -entry mutualMain -inline-all-functions

RWStructuredBuffer<int> outBuf;

int fact(int n) { if (n <= 1) return 1; return n * fact(n - 1); }

int isEven(int n);
int isOdd(int n) { if (n == 0) return 0; return isEven(n - 1); }
int isEven(int n) { if (n == 0) return 1; return isOdd(n - 1); }

// CHECK: E55201
[numthreads(1, 1, 1)]
void directMain() { outBuf[0] = fact(5); }

[numthreads(1, 1, 1)]
void mutualMain() { outBuf[0] = isEven(10); }
