Texture2D t0 : register(t0);

void main(float4 vpos : SV_POSITION, out float4 col : SV_TARGET)
{
	col = t0.Load(int3(vpos.xy, 0));
	col.a = 1.0; // Clear alpha channel
}
