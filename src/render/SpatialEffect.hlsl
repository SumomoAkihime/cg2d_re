cbuffer View : register(b0)
{
    float2 extent;
    float2 origin;
    float zoom;
    float side;
    float sceneTexture;
    float padding;
};
struct Input
{
    float3 position : POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float split : TEXCOORD1;
    float4 secondary : COLOR1;
};
struct Output
{
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float split : TEXCOORD1;
    float4 secondary : COLOR1;
};
Output VSMain(Input input)
{
    Output output;
    float2 pixel = origin + float2(input.position.x,
        input.position.z * 0.5 - input.position.y * 0.866025404) * zoom;
    float depth = 0.5 + (-input.position.z * 0.866025404 - input.position.y * 0.5) / 8192.0;
    output.position = float4(pixel.x * 2.0 / extent.x - 1.0, 1.0 - pixel.y * 2.0 / extent.y, depth, 1.0);
    output.uv = input.uv;
    output.color = input.color;
    output.secondary = input.secondary;
    output.split = side < 0.0 ? -input.split - 0.0001 : input.split;
    return output;
}
Texture2D image : register(t0);
SamplerState imageSampler : register(s0);
float4 PSMain(Output input) : SV_TARGET
{
    clip(input.split);
    float2 uv = input.uv + sceneTexture * input.position.xy / extent;
    float4 color = image.Sample(imageSampler, uv) * input.color;
    color.rgb += input.secondary.rgb;
    clip(color.a - 0.003);
    return color;
}
float4 PSAdditive(Output input) : SV_TARGET
{
    clip(input.split);
    clip(input.color.a - 0.003);
    // ONE+ONE 消费原 RGB。原导力贴图中 Alpha 为零的有色像素同样参与加色。
    float2 uv = input.uv + sceneTexture * input.position.xy / extent;
    float3 color = (image.Sample(imageSampler, uv).rgb * input.color.rgb + input.secondary.rgb) * input.color.a;
    return float4(color, input.color.a);
}
float4 PSMultiply(Output input) : SV_TARGET
{
    clip(input.split);
    float2 uv = input.uv + sceneTexture * input.position.xy / extent;
    float3 color = image.Sample(imageSampler, uv).rgb * input.color.rgb + input.secondary.rgb;
    return float4(color, input.color.a);
}
