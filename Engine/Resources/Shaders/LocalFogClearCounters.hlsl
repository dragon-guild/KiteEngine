cbuffer ClearCB : register(b0, space0) {
    uint4 u_GridDims;
};
#if defined(__spirv__)
[[vk::image_format("r32ui")]]
#endif
RWTexture3D<uint>        u_FroxelVolumeCount : register(u0, space2);
RWStructuredBuffer<uint> g_LocalFogTelemetry : register(u1, space2);

[numthreads(4, 4, 4)]
void CSClear(uint3 dtid : SV_DispatchThreadID) {
    if (dtid.x == 0u && dtid.y == 0u && dtid.z == 0u) {
        g_LocalFogTelemetry[0] = 0u;
        g_LocalFogTelemetry[1] = 0u;
        g_LocalFogTelemetry[2] = 0u;
        g_LocalFogTelemetry[3] = 0u;
    }
    if (dtid.x < u_GridDims.x && dtid.y < u_GridDims.y && dtid.z < u_GridDims.z) {
        u_FroxelVolumeCount[dtid] = 0u;
    }
}
