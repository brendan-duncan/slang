// With -min-precision-as-32bit, 16-bit types in structured buffers and cbuffer arrays are laid out at
// 32 bits, as the generated code stores them. Without the option (CTRL, SPIR-V with native 16-bit
// types) they keep their 16-bit layout.
//TEST:REFLECTION(filecheck=CHECK):-target spirv -min-precision-as-32bit -stage compute -entry main -warnings-disable 30081
//TEST:REFLECTION(filecheck=CHECK):-target wgsl -min-precision-as-32bit -stage compute -entry main -warnings-disable 30081
//TEST:REFLECTION(filecheck=CTRL):-target spirv -stage compute -entry main -warnings-disable 30081

struct S
{
    float a;
    half b;
    half2 c;
    min16uint d;
    float e;
};
StructuredBuffer<S> sb;
RWStructuredBuffer<half4> rw;
cbuffer C
{
    half arr[3];
    float tail;
};

// CHECK: "name": "b",
// CHECK: "offset": 4, "size": 4,
// CHECK: "name": "c",
// CHECK: "offset": 8, "size": 8,
// CHECK: "name": "d",
// CHECK: "offset": 16, "size": 4,
// CHECK: "name": "e",
// CHECK: "offset": 20,
// CHECK: "name": "rw",
// CHECK: "value": 16,
// CHECK: "name": "arr",
// CHECK: "uniformStride": 16,
// CHECK: "name": "tail",
// CHECK: "offset": 48,

// CTRL: "name": "b",
// CTRL: "offset": 4, "size": 2,
// CTRL: "name": "c",
// CTRL: "offset": 8, "size": 4,
// CTRL: "name": "d",
// CTRL: "offset": 12, "size": 2,
// CTRL: "name": "e",
// CTRL: "offset": 16,
// CTRL: "name": "rw",
// CTRL: "value": 8,

[numthreads(1, 1, 1)]
void main()
{
    rw[0] = sb[0].b + half(sb[0].d) + sb[0].c.x + half(sb[0].e) + arr[1] + tail;
}
