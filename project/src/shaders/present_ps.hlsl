#include "common.hlsli"

// Scales the finished frame into the window.
//   mode 0: bilinear
//   mode 1: sharp bilinear (nearest inside texels, blended only at texel edges)
//   mode 2: integer / nearest
float4 PSMain(FullscreenVaryings i) : SV_Target0
{
    float mode = g_post.params.y;
    float2 texel = i.uv * g_post.srcSize.xy;

    if (mode > 1.5)
        return float4(g_src.SampleLevel(g_point, i.uv, 0).rgb, 1.0);

    if (mode > 0.5)
    {
        // Width of the blend band in source texels: one destination pixel.
        float2 scale = g_post.dstRect.zw * g_post.srcSize.zw;
        float2 base = floor(texel - 0.5) + 0.5;
        float2 f = texel - base;
        float2 band = 1.0 / max(scale, 1.0);
        f = saturate((f - 0.5) / band + 0.5);
        return float4(g_src.SampleLevel(g_linear, (base + f) * g_post.srcSize.zw, 0).rgb, 1.0);
    }

    return float4(g_src.SampleLevel(g_linear, i.uv, 0).rgb, 1.0);
}
