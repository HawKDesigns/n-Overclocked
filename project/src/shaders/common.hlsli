// Shared declarations for the renderer's own fullscreen passes.
// Set 0: b0 = PostConstants, t16 = source image, s32 = linear sampler, s33 = point sampler.

struct PostConstants
{
    float4 srcSize;      // xy = source size in texels, zw = 1 / size
    float4 dstRect;      // xy = destination origin, zw = destination size (pixels)
    float4 params;       // x = sharpen strength, y = filter mode, z = integer scale, w = unused
};

[[vk::binding(0, 0)]] ConstantBuffer<PostConstants> g_post : register(b0, space0);
[[vk::binding(16, 0)]] Texture2D<float4> g_src : register(t16, space0);
[[vk::binding(32, 0)]] SamplerState g_linear : register(s32, space0);
[[vk::binding(33, 0)]] SamplerState g_point : register(s33, space0);

struct FullscreenVaryings
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float Luma(float3 c)
{
    return dot(c, float3(0.299, 0.587, 0.114));
}
