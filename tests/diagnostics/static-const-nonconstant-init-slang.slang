// In the Slang language a `static const` global must still have a constant initializer.
//DIAGNOSTIC_TEST:SIMPLE(filecheck=CHECK,exit-code=2):-target spirv -stage fragment -entry main

//CHECK: E31226
//CHECK: static const global initializer must be a compile-time constant
cbuffer Props : register(b0)
{
    float4 spriteProps;
};

static const uint spriteInternal = asuint(spriteProps.x);

float4 main() : SV_Target
{
    return float4((float)spriteInternal, 0, 0, 1);
}
