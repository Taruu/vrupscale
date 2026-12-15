// Only called on final output with debugTint enabled. The grid is fixed to the
// visible eye image, independent of the work region, gaze and render scale.
float3 DebugGrid(float2 pixel, float2 size, float3 colour)
{
    float side = min(size.x, size.y);
    float2 d = abs(pixel + 0.5 - size * 0.5);
    float radius = 0.18 * side;
    float edge = max(d.x, d.y);
    float border = abs(edge - radius);
    float2 bars = abs(d - radius / 3.0);
    float stroke = min(border, max(edge - radius, min(bars.x, bars.y)));
    float width = max(1.0, 0.004 * side);
    float outline = max(1.0, 0.0025 * side);
    float3 ink = border <= width + 0.5 ? float3(1,1,0) : float3(0,1,1);
    colour *= saturate(stroke - width - outline + 0.5);
    return lerp(colour, ink, saturate(width + 0.5 - stroke));
}
