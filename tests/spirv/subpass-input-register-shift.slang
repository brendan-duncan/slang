//TEST:SIMPLE(filecheck=CHECK): -target spirv-asm -stage fragment -entry fragMain -fvk-t-shift 30000 0 -fvk-s-shift 20000 0

// With register shifts, a subpass input is laid out as a shader resource (t register) and also has an
// input attachment index. The index is not storage, so it must not conflict with the address space of
// the shader resource (which used to abort with "conflicting resource uses").

[[vk::input_attachment_index(0)]] SubpassInput<float4> fbInput;
Texture2D<float4> tex;
SamplerState samp;

float4 fragMain(float4 pos : SV_Position) : SV_Target
{
    return fbInput.SubpassLoad() + tex.Sample(samp, pos.xy);
}

// CHECK-DAG: OpDecorate %fbInput Binding 30000
// CHECK-DAG: OpDecorate %fbInput InputAttachmentIndex 0
// CHECK-DAG: OpDecorate %tex Binding 30001
// CHECK-DAG: OpDecorate %samp Binding 20000
