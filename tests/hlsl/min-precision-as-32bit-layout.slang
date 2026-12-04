// With -min-precision-as-32bit every 16-bit type is compiled at 32 bits, so reflection must lay it
// out at 32 bits too. Otherwise the reported offsets after a half/min16 member disagree with the
// generated code (here `after` would be reflected at offset 24 while the WGSL places it at 32).
//TEST:REFLECTION(filecheck=CHECK):-target wgsl -min-precision-as-32bit -stage fragment -entry main
//TEST:SIMPLE(filecheck=WGSL): -target wgsl -min-precision-as-32bit -stage fragment -entry main

cbuffer Params
{
    float before;
    half4 color;
    float after;
    min16int2 ints;
    min16uint count;
    half3x3 m;
};

// CHECK: "name": "before",
// CHECK: "offset": 0,
// CHECK: "name": "color",
// CHECK: "offset": 16,
// CHECK: "size": 16,
// CHECK: "name": "after",
// CHECK: "offset": 32,
// CHECK: "name": "ints",
// CHECK: "offset": 40,
// CHECK: "size": 8,
// CHECK: "name": "count",
// CHECK: "offset": 48,
// CHECK: "size": 4,
// CHECK: "name": "m",
// CHECK: "offset": 64,
// CHECK: "size": 48,

// WGSL-NOT: f16
// WGSL: @fragment

float4 main(half4 tint : COLOR0) : SV_Target
{
    return before + color * tint + after + ints.x + count + m[0].x;
}
