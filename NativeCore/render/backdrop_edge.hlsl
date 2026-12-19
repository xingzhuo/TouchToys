// Only off-monitor ROI strips are shaded. The scratch resources hold two
// rows and two columns, not an entire second ROI. No capture frame retained.
cbuffer EdgeParams : register(b0)
{
    int2 Origin;
    int2 Extent;
};
Texture2D EdgeRows : register(t0);
Texture2D EdgeColumns : register(t1);
float4 PS(float4 position : SV_Position) : SV_Target
{
    int2 pixel = int2(position.xy) + Origin;
    int2 clamped = clamp(pixel, int2(0,0), Extent - 1);
    if (pixel.y < 0)
        return EdgeRows.Load(int3(clamped.x, 0, 0));
    if (pixel.y >= Extent.y)
        return EdgeRows.Load(int3(clamped.x, 1, 0));
    return EdgeColumns.Load(int3(pixel.x < 0 ? 0 : 1, clamped.y, 0));
}