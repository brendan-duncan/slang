// half-conversion.slang

//TEST:SIMPLE(filecheck=SPIRV):-target spirv-assembly -entry main -stage fragment

// f16tof32 lowers to GLSL.std.450 UnpackHalf2x16, without 16-bit types.
// SPIRV: UnpackHalf2x16
// SPIRV-NOT: OpUConvert

cbuffer C
{
	uint4 u;
}

float4 main() : SV_Target
{
	return f16tof32(u);
}
