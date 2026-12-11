// With -min-precision-as-32bit a `half` is compiled at 32 bits, so a half literal keeps float
// precision (as with DXC without -enable-16bit-types). It used to be rounded to 16 bits when the
// literal was created, before the type was lowered: 0.04 became 0.040008544921875.
// Without the option the literals are real 16-bit values and stay rounded.
//TEST:SIMPLE(filecheck=CHECK): -target wgsl -min-precision-as-32bit -stage fragment -entry main
//TEST:SIMPLE(filecheck=F16): -target wgsl -stage fragment -entry main

cbuffer Params
{
    half4 color;
};

// CHECK-NOT: f16
// CHECK-NOT: 0.040008544921875
// CHECK-NOT: 0.199951171875
// CHECK: 0.039999999105930328f
// CHECK: 0.20000000298023224f
// CHECK: 0.15000000596046448f
// CHECK-DAG: 0.0099999997764825821f
// A half literal out of 16-bit range is a plain 32-bit value (no conversion to inf).
// CHECK-DAG: 7.0e+04f

// F16: 0.040008544921875
// F16: 0.199951171875
// F16-DAG: 0.01000213623046875
// WGSL has no infinity literal, so the out-of-range half is converted from an f32 infinity.
// F16-DAG: f16(_slang_getInfinity(true))

float4 main() : SV_Target
{
    half converted = 0.04;
    half4 suffixed = half4(0.2h, 1.5e-1H, 0.04hf, 0.2h);
    half4 more = half4(0.04fh, 0.04FH, 0.04HF, 1e-2h);
    half big = 70000.0h;
    return color * converted + suffixed + more * big;
}
