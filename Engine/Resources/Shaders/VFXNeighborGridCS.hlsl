// Copyright 2026 Nguyen Phong (phong-nn) <nguyenphong0210pt@gmail.com>
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

// =============================================================================
// Kite Engine - VFXNeighborGridCS.hlsl (M69-C0)
// Ordered 3-Stage GPU Simulation spatial-hash neighbor query kernel.
// Entry points: CSClearGrid, CSInsertParticles, CSComputeNeighborForces
// =============================================================================

static const uint kMaxParticlesPerCell = 8u;

struct VFXNeighborParticle {
    float3 Position;
    float  Age;
    float3 Velocity;
    float  Lifetime;
    float  StartSize;
    float  EndSize;
    float  Rotation;
    float  AngularVelocity;
    float4 StartColor;
    float4 CustomData;
    uint   SeedUID;
    uint   AliveFlags;
    uint   Pad0;
    uint   Pad1;
};

cbuffer NeighborGridParams : register(b0, space0) {
    float4 u_CellSizeAndDt;       // x = cellSize, y = invCellSize, z = dt, w = repulsionStrength
    float4 u_BoundsMinAndRadius;  // xyz = gridMin, w = interactionRadius
    uint4  u_GridDimsAndCount;    // x = gridRes, y = totalCells, z = particleCapacity, w = pad
    uint4  u_Padding[13];
};

RWStructuredBuffer<uint>                u_CellCounts  : register(u0, space1);
RWStructuredBuffer<uint>                u_CellIndices : register(u1, space1);
RWStructuredBuffer<VFXNeighborParticle> u_Particles   : register(u2, space1);
StructuredBuffer<uint>                  u_AliveList   : register(t0, space1);
StructuredBuffer<uint>                  u_Counters    : register(t1, space1);

uint HashCell3D(int3 cell, uint gridRes) {
    const uint x = (uint)((cell.x % (int)gridRes + (int)gridRes) % (int)gridRes);
    const uint y = (uint)((cell.y % (int)gridRes + (int)gridRes) % (int)gridRes);
    const uint z = (uint)((cell.z % (int)gridRes + (int)gridRes) % (int)gridRes);
    return (x + y * gridRes + z * gridRes * gridRes) % max(1u, u_GridDimsAndCount.y);
}

int3 WorldToCell(float3 pos) {
    return (int3)floor((pos - u_BoundsMinAndRadius.xyz) * u_CellSizeAndDt.y);
}

[numthreads(64, 1, 1)]
void CSClearGrid(uint3 dtid : SV_DispatchThreadID) {
    const uint cellIdx = dtid.x;
    if (cellIdx >= u_GridDimsAndCount.y) return;
    u_CellCounts[cellIdx] = 0u;
}

[numthreads(64, 1, 1)]
void CSInsertParticles(uint3 dtid : SV_DispatchThreadID) {
    const uint aliveCount = min(u_Counters[0], u_GridDimsAndCount.z);
    if (dtid.x >= aliveCount) return;

    const uint pIdx = u_AliveList[dtid.x];
    if (pIdx >= u_GridDimsAndCount.z) return;

    const VFXNeighborParticle p = u_Particles[pIdx];
    if ((p.AliveFlags & 1u) == 0u) return;

    const uint cellIdx = HashCell3D(WorldToCell(p.Position), max(1u, u_GridDimsAndCount.x));
    uint slot = 0u;
    InterlockedAdd(u_CellCounts[cellIdx], 1u, slot);
    if (slot < kMaxParticlesPerCell) {
        u_CellIndices[cellIdx * kMaxParticlesPerCell + slot] = pIdx;
    }
}

[numthreads(64, 1, 1)]
void CSComputeNeighborForces(uint3 dtid : SV_DispatchThreadID) {
    const uint aliveCount = min(u_Counters[0], u_GridDimsAndCount.z);
    if (dtid.x >= aliveCount) return;

    const uint pIdx = u_AliveList[dtid.x];
    if (pIdx >= u_GridDimsAndCount.z) return;

    VFXNeighborParticle p = u_Particles[pIdx];
    if ((p.AliveFlags & 1u) == 0u) return;

    const uint gridRes = max(1u, u_GridDimsAndCount.x);
    const int3 baseCell = WorldToCell(p.Position);
    const float radius = max(0.01f, u_BoundsMinAndRadius.w);
    const float radiusSq = radius * radius;
    const float repulsion = u_CellSizeAndDt.w;
    const float dt = u_CellSizeAndDt.z;

    float3 forceAccum = float3(0.0f, 0.0f, 0.0f);
    [unroll]
    for (int oz = -1; oz <= 1; ++oz) {
        [unroll]
        for (int oy = -1; oy <= 1; ++oy) {
            [unroll]
            for (int ox = -1; ox <= 1; ++ox) {
                const uint cellIdx = HashCell3D(baseCell + int3(ox, oy, oz), gridRes);
                const uint count = min(u_CellCounts[cellIdx], kMaxParticlesPerCell);
                const uint baseSlot = cellIdx * kMaxParticlesPerCell;
                for (uint s = 0u; s < count; ++s) {
                    const uint qIdx = u_CellIndices[baseSlot + s];
                    if (qIdx == pIdx || qIdx >= u_GridDimsAndCount.z) continue;
                    const float3 delta = p.Position - u_Particles[qIdx].Position;
                    const float distSq = dot(delta, delta);
                    if (distSq > 1e-6f && distSq < radiusSq) {
                        const float dist = sqrt(distSq);
                        const float w = 1.0f - (dist / radius);
                        forceAccum += (delta / dist) * (w * repulsion);
                    }
                }
            }
        }
    }

    p.Velocity += forceAccum * dt;
    u_Particles[pIdx] = p;
}
