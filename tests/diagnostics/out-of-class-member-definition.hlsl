//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2):-target spirv -stage compute -entry main
// Invalid out-of-class member definitions give clean diagnostics (no crash).

struct S { uint f(); uint g(); };

// CHECK: E20027
uint T::f() { return 1u; }
// CHECK: E20028
int S::x;
// CHECK: E20028
int S::y = 1;
[numthreads(1, 1, 1)]
void main() {}
