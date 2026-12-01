// Multi-resolution bloom passes. Color inputs and outputs are linear HDR.
Texture2D SourceTexture : register(t0);
Texture2D LevelTexture : register(t1);
SamplerState LinearSampler : register(s0);

cbuffer BloomBuffer : register(b1)
{
    float2 TexelSize;
    float BloomThreshold;
    float BloomIntensity;
    float BloomRadius;
    float3 BloomPadding; // x: soft knee, y: HDR clamp
};

struct ScreenVertex
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

float3 SampleSource(float2 uv, float2 delta)
{
    return SourceTexture.SampleLevel(LinearSampler, uv + delta * TexelSize, 0).rgb;
}

// A 13-point area filter used for the half-resolution pyramid.
float3 Downsample13(float2 uv)
{
    float3 result = SampleSource(uv, float2(0, 0)) * 0.125f;
    result += (SampleSource(uv, float2(-1, 0)) + SampleSource(uv, float2(1, 0))
        + SampleSource(uv, float2(0, -1)) + SampleSource(uv, float2(0, 1))) * 0.0625f;
    result += (SampleSource(uv, float2(-1, -1)) + SampleSource(uv, float2(1, -1))
        + SampleSource(uv, float2(-1, 1)) + SampleSource(uv, float2(1, 1))) * 0.03125f;
    result += (SampleSource(uv, float2(-0.5f, -0.5f)) + SampleSource(uv, float2(0.5f, -0.5f))
        + SampleSource(uv, float2(-0.5f, 0.5f)) + SampleSource(uv, float2(0.5f, 0.5f))) * 0.125f;
    return result;
}

float4 PSPrefilter(ScreenVertex input) : SV_Target
{
    const float3 color = min(max(Downsample13(input.uv), 0.0f), BloomPadding.y);
    const float brightness = max(color.r, max(color.g, color.b));
    const float knee = BloomThreshold * BloomPadding.x + 0.00001f;
    const float soft = clamp(brightness - BloomThreshold + knee, 0.0f, 2.0f * knee);
    const float contribution = max(soft * soft / (4.0f * knee), brightness - BloomThreshold);
    return float4(color * (contribution / max(brightness, 0.00001f)), 1.0f);
}

float4 PSDownsample(ScreenVertex input) : SV_Target
{
    return float4(Downsample13(input.uv), 1.0f);
}

float3 TentSource(float2 uv)
{
    const float2 d = TexelSize * BloomRadius;
    float3 sum = SourceTexture.SampleLevel(LinearSampler, uv, 0).rgb * 4.0f;
    sum += (SourceTexture.SampleLevel(LinearSampler, uv + float2(d.x, 0), 0).rgb
        + SourceTexture.SampleLevel(LinearSampler, uv - float2(d.x, 0), 0).rgb
        + SourceTexture.SampleLevel(LinearSampler, uv + float2(0, d.y), 0).rgb
        + SourceTexture.SampleLevel(LinearSampler, uv - float2(0, d.y), 0).rgb) * 2.0f;
    sum += SourceTexture.SampleLevel(LinearSampler, uv + d, 0).rgb
        + SourceTexture.SampleLevel(LinearSampler, uv - d, 0).rgb
        + SourceTexture.SampleLevel(LinearSampler, uv + float2(d.x, -d.y), 0).rgb
        + SourceTexture.SampleLevel(LinearSampler, uv + float2(-d.x, d.y), 0).rgb;
    return sum * 0.0625f;
}

float4 PSUpsample(ScreenVertex input) : SV_Target
{
    return float4(TentSource(input.uv) + LevelTexture.SampleLevel(LinearSampler, input.uv, 0).rgb, 1.0f);
}

float4 PSComposite(ScreenVertex input) : SV_Target
{
    const float4 source = LevelTexture.SampleLevel(LinearSampler, input.uv, 0);
    return float4(source.rgb + TentSource(input.uv) * BloomIntensity, source.a);
}
