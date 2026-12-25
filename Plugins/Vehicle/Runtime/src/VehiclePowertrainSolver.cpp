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

#include "KiteVehicle/VehiclePowertrainSolver.hpp"

#include <algorithm>
#include <cmath>

namespace KiteVehicle {
namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kMaxTwistRad = 4.0f;
constexpr float kMinInertia = 0.02f;

float SafeInertia(float inertia) noexcept {
    return (std::isfinite(inertia) && inertia >= kMinInertia) ? inertia : kMinInertia;
}

float ReducedInertia(float ia, float ib) noexcept {
    const float a = SafeInertia(ia);
    const float b = SafeInertia(ib);
    return (a * b) / (a + b);
}

void ClampSpringDamper(float& k, float& c, float iRed, float subDt) noexcept {
    const float safeDt = std::max(subDt, 1e-5f);
    const float maxC = (0.42f * iRed) / safeDt;
    const float maxK = (0.16f * iRed) / (safeDt * safeDt);
    k = std::clamp(std::isfinite(k) ? k : 0.0f, 0.0f, maxK);
    c = std::clamp(std::isfinite(c) ? c : 0.0f, 0.0f, maxC);
}

float ComputeEffectiveTorqueCap(const PowertrainNode& node, float subDt) noexcept {
    float eff = std::clamp(std::isfinite(node.Efficiency) ? node.Efficiency : 0.95f, 0.1f, 1.0f);
    (void)subDt;
    return eff;
}

bool Normalize3(const float v[3], float out[3]) noexcept {
    const float lenSq = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (!std::isfinite(lenSq) || lenSq <= 1e-10f) {
        out[0] = 0.0f; out[1] = 0.0f; out[2] = 1.0f;
        return false;
    }
    const float inv = 1.0f / std::sqrt(lenSq);
    out[0] = v[0] * inv; out[1] = v[1] * inv; out[2] = v[2] * inv;
    return true;
}

} // namespace

float GetGearboxTotalRatio(const PowertrainNode& gb) noexcept {
    if (gb.ShiftTimerSec > 0.0f || gb.CurrentGear == 0) return 0.0f;
    const float finalDrive = (std::isfinite(gb.FinalDriveRatio) && std::fabs(gb.FinalDriveRatio) > 1e-4f)
        ? gb.FinalDriveRatio : 1.0f;
    if (gb.CurrentGear < 0) {
        return gb.ReverseRatio * finalDrive;
    }
    const std::uint32_t gearCount = std::clamp<std::uint32_t>(gb.GearCount, 1u, kMaxPowertrainGearRatios);
    const std::uint32_t idx = std::min<std::uint32_t>(static_cast<std::uint32_t>(gb.CurrentGear - 1), gearCount - 1u);
    return gb.GearRatios[idx] * finalDrive;
}

float SamplePowerSourceTorqueFactor(const PowertrainNode& src, float rpm) noexcept {
    const float redline = std::max(src.RedlineRpm, src.IdleRpm + 500.0f);
    if (!std::isfinite(rpm) || rpm < 0.0f) return 0.0f;
    if (rpm >= redline) return 0.0f;

    if (static_cast<PowerSourceKind>(src.SubKind) == PowerSourceKind::Electric) {
        const float baseRpm = std::max(src.PeakTorqueRpm, 500.0f);
        if (rpm <= baseRpm) return 1.0f;
        // Constant-power field-weakening region above base RPM.
        return std::clamp(baseRpm / std::max(rpm, 1.0f), 0.1f, 1.0f);
    }

    const float u = std::clamp(rpm / redline, 0.0f, 1.0f);
    const float scaled = u * static_cast<float>(kTorqueCurvePoints - 1u);
    const std::size_t i0 = std::min<std::size_t>(static_cast<std::size_t>(scaled), kTorqueCurvePoints - 2u);
    const float frac = scaled - static_cast<float>(i0);
    const float f0 = src.TorqueCurve[i0];
    const float f1 = src.TorqueCurve[i0 + 1u];
    return std::clamp(f0 + (f1 - f0) * frac, 0.0f, 1.5f);
}

void ComputeDriveshaftGeometry(const float srcWorldPos[3],
                               const float srcWorldAxis[3],
                               const float dstWorldPos[3],
                               const float dstWorldAxis[3],
                               float& outLength,
                               float& outMaxGimbalAngleDeg) noexcept {
    if (!srcWorldPos || !dstWorldPos || !srcWorldAxis || !dstWorldAxis) {
        outLength = 0.0f;
        outMaxGimbalAngleDeg = 0.0f;
        return;
    }
    const float dx = dstWorldPos[0] - srcWorldPos[0];
    const float dy = dstWorldPos[1] - srcWorldPos[1];
    const float dz = dstWorldPos[2] - srcWorldPos[2];
    const float lenSq = dx * dx + dy * dy + dz * dz;
    if (!std::isfinite(lenSq) || lenSq <= 1e-10f) {
        outLength = 0.0f;
        outMaxGimbalAngleDeg = 0.0f;
        return;
    }
    const float len = std::sqrt(lenSq);
    outLength = len;
    const float dir[3] = { dx / len, dy / len, dz / len };
    float a0[3]{}, a1[3]{};
    Normalize3(srcWorldAxis, a0);
    Normalize3(dstWorldAxis, a1);

    const float dot0 = std::clamp(std::fabs(a0[0] * dir[0] + a0[1] * dir[1] + a0[2] * dir[2]), 0.0f, 1.0f);
    const float dot1 = std::clamp(std::fabs(a1[0] * dir[0] + a1[1] * dir[1] + a1[2] * dir[2]), 0.0f, 1.0f);
    const float ang0 = std::acos(dot0);
    const float ang1 = std::acos(dot1);
    outMaxGimbalAngleDeg = std::max(ang0, ang1) * (180.0f / kPi);
}

void StepPowertrainGraph(PowertrainNode* nodes,
                         std::size_t nodeCount,
                         PowertrainEdge* edges,
                         std::size_t edgeCount,
                         const PowertrainStepSettings& settings,
                         PowertrainWorkspace& ws) noexcept {
    if (!nodes || nodeCount == 0u || !std::isfinite(settings.DeltaTime) || settings.DeltaTime <= 0.0f) {
        return;
    }
    // Ensure workspace storage never allocates during steady-state stepping once reserved.
    if (ws.NetTorques.size() != nodeCount) ws.NetTorques.assign(nodeCount, 0.0f);
    if (ws.DiffTwistA.size() != nodeCount) ws.DiffTwistA.assign(nodeCount, 0.0f);
    if (ws.DiffTwistB.size() != nodeCount) ws.DiffTwistB.assign(nodeCount, 0.0f);
    if (ws.DiffLockTwist.size() != nodeCount) ws.DiffLockTwist.assign(nodeCount, 0.0f);

    const std::uint32_t subSteps = std::clamp<std::uint32_t>(settings.SubSteps, 1u, 16u);
    const float dt = std::min(settings.DeltaTime, 0.05f);
    const float subDt = dt / static_cast<float>(subSteps);

    // Pre-update per-frame discrete states (shift timers & arcade auto-shift).
    for (std::size_t i = 0u; i < nodeCount; ++i) {
        PowertrainNode& n = nodes[i];
        n.TransmittedTorqueA = 0.0f;
        n.TransmittedTorqueB = 0.0f;
        n.RegenPowerKw = 0.0f;
        n.FuelDemandRate = 0.0f;
        if (n.Kind == PowertrainNodeKind::Gearbox) {
            if (n.TargetGear != n.CurrentGear && n.ShiftTimerSec <= 0.0f) {
                n.ShiftTimerSec = std::max(0.0f, n.ShiftDurationSec);
                if (n.ShiftTimerSec <= 0.0f) {
                    n.CurrentGear = n.TargetGear;
                }
            } else if (n.ShiftTimerSec > 0.0f) {
                n.ShiftTimerSec -= dt;
                if (n.ShiftTimerSec <= 0.0f) {
                    n.ShiftTimerSec = 0.0f;
                    n.CurrentGear = n.TargetGear;
                }
            }
            if (settings.ArcadeAssist && n.ShiftTimerSec <= 0.0f && n.CurrentGear > 0) {
                const float rpm = std::fabs(n.Omega) * kRadPerSecToRpm;
                const std::uint32_t maxG = std::clamp<std::uint32_t>(n.GearCount, 1u, kMaxPowertrainGearRatios);
                if (rpm > 6200.0f && n.CurrentGear < static_cast<std::int32_t>(maxG)) {
                    n.TargetGear = n.CurrentGear + 1;
                } else if (rpm < 1900.0f && n.CurrentGear > 1) {
                    n.TargetGear = n.CurrentGear - 1;
                }
            }
        }
    }

    // Track differential output edge pairs per node inside inner loop without allocating.
    for (std::uint32_t step = 0u; step < subSteps; ++step) {
        for (std::size_t i = 0u; i < nodeCount; ++i) ws.NetTorques[i] = 0.0f;

        // 1. Evaluate active PowerSource prime-mover torques.
        for (std::size_t i = 0u; i < nodeCount; ++i) {
            PowertrainNode& n = nodes[i];
            if (n.Kind != PowertrainNodeKind::PowerSource) continue;

            const bool isEV = (static_cast<PowerSourceKind>(n.SubKind) == PowerSourceKind::Electric);
            const float rpm = n.Omega * kRadPerSecToRpm;
            float torque = 0.0f;

            if (!n.IsRunning || n.IsStalled) {
                torque = 0.0f;
                n.PowerOutputKw = 0.0f;
                n.CurrentTorqueNm = 0.0f;
                continue;
            }

            if (isEV) {
                const float cmd = std::clamp(n.Throttle, -1.0f, 1.0f);
                const float factor = SamplePowerSourceTorqueFactor(n, std::fabs(rpm));
                if (cmd >= 0.0f) {
                    if (cmd > 1e-3f) {
                        torque = cmd * n.MaxTorqueNm * factor;
                    } else if (n.Omega > 1.0f) {
                        // Gentle regenerative coasting drag.
                        torque = -std::min(n.EngineBrakingNm, n.MaxTorqueNm * 0.2f);
                    }
                } else {
                    // Explicit regenerative braking command.
                    if (n.Omega > 0.5f) {
                        torque = cmd * n.MaxTorqueNm * factor;
                    } else {
                        torque = cmd * n.MaxTorqueNm * factor;
                    }
                }
                if (n.Omega > 0.5f && torque < 0.0f) {
                    n.RegenPowerKw = (-torque * n.Omega * 0.001f) * std::clamp(n.RegenEfficiency, 0.0f, 1.0f);
                }
                n.FuelDemandRate = std::max(0.0f, torque * n.Omega * 0.001f); // kW electrical draw
            } else {
                const float thr = std::clamp(n.Throttle, 0.0f, 1.0f);
                const float idleRad = n.IdleRpm * kRpmToRadPerSec;
                const float stallRad = n.StallRpm * kRpmToRadPerSec;

                if (rpm >= n.RedlineRpm) {
                    torque = -n.EngineBrakingNm;
                } else if (thr > 1e-3f) {
                    torque = thr * n.MaxTorqueNm * SamplePowerSourceTorqueFactor(n, std::max(0.0f, rpm));
                } else {
                    // Idle governor in ArcadeAssist or when spinning near idle; engine braking above idle.
                    if (n.Omega < idleRad && (settings.ArcadeAssist || n.Omega >= stallRad)) {
                        torque = std::min(n.MaxTorqueNm * 0.25f, (idleRad - n.Omega) * 4.0f);
                    } else if (n.Omega > idleRad) {
                        torque = -n.EngineBrakingNm * std::clamp((n.Omega - idleRad) / std::max(idleRad, 1.0f), 0.1f, 1.5f);
                    }
                }

                if (!settings.ArcadeAssist && n.Omega < stallRad && thr < 0.25f) {
                    n.IsStalled = 1u;
                    n.IsRunning = 0u;
                    torque = 0.0f;
                }
                n.FuelDemandRate = (0.05f + 0.95f * thr) * std::max(0.0f, rpm / std::max(n.RedlineRpm, 1.0f));
            }

            n.CurrentTorqueNm = torque;
            n.PowerOutputKw = (torque * n.Omega) * 0.001f;
            ws.NetTorques[i] += torque;
        }

        // 2. Evaluate all edge couplings (handles trees and arbitrary cycles).
        for (std::size_t eIdx = 0u; eIdx < edgeCount; ++eIdx) {
            PowertrainEdge& e = edges[eIdx];
            if (!e.Active || e.FromNode >= nodeCount || e.ToNode >= nodeCount || e.FromNode == e.ToNode) {
                e.LastTorqueNm = 0.0f;
                continue;
            }
            PowertrainNode& a = nodes[e.FromNode];
            PowertrainNode& b = nodes[e.ToNode];

            // Driveshaft shear checks and disconnected pass-through.
            if (a.Kind == PowertrainNodeKind::Driveshaft) {
                if (a.IsSheared) {
                    e.TwistAngleRad = 0.0f;
                    e.LastTorqueNm = 0.0f;
                    continue;
                }
                if (settings.AllowShear) {
                    if (a.CurrentGimbalAngleDeg > a.MaxShaftAngleDeg ||
                        a.CurrentLength < a.MinLength ||
                        a.CurrentLength > a.MaxLength) {
                        a.IsSheared = 1u;
                        e.TwistAngleRad = 0.0f;
                        e.LastTorqueNm = 0.0f;
                        continue;
                    }
                }
            }

            // Case A: Clutch friction coupling (Coulomb + viscous lock).
            if (a.Kind == PowertrainNodeKind::Clutch) {
                float eng = std::clamp(a.ClutchEngagement, 0.0f, 1.0f);
                if (settings.ArcadeAssist && a.Omega < (a.StallRpm + 250.0f) * kRpmToRadPerSec) {
                    // Anti-stall slip modulation in ArcadeAssist mode.
                    const float assistCap = std::clamp((a.Omega - a.StallRpm * kRpmToRadPerSec) / 30.0f, 0.05f, 1.0f);
                    eng = std::min(eng, assistCap);
                }
                const float maxCap = std::max(0.0f, a.MaxTorqueNm) * eng;
                const float dOmega = a.Omega - b.Omega;
                a.SlipAngularVel = std::fabs(dOmega);
                const float iRed = ReducedInertia(a.Inertia, b.Inertia);
                const float cLock = (0.40f * iRed) / subDt;
                const float tau = std::clamp(cLock * dOmega, -maxCap, maxCap);
                ws.NetTorques[e.FromNode] -= tau;
                ws.NetTorques[e.ToNode] += tau;
                e.LastTorqueNm = tau;
                a.TransmittedTorqueA = tau;
                a.CurrentTorqueNm = tau;
                continue;
            }

            // Case A2: Freewheeling one-way sprag clutch (autorotation overrun).
            if (a.Kind == PowertrainNodeKind::FreewheelingClutch) {
                const float dOmega = a.Omega - b.Omega;
                if (dOmega >= 0.0f) {
                    const float maxCap = std::max(0.0f, a.MaxTorqueNm);
                    const float iRed = ReducedInertia(a.Inertia, b.Inertia);
                    const float cLock = (0.40f * iRed) / subDt;
                    const float tau = std::clamp(cLock * dOmega, 0.0f, maxCap);
                    ws.NetTorques[e.FromNode] -= tau;
                    ws.NetTorques[e.ToNode] += tau;
                    e.LastTorqueNm = tau;
                    a.SlipAngularVel = 0.0f;
                    a.TransmittedTorqueA = tau;
                    a.CurrentTorqueNm = tau;
                } else {
                    // Overrunning freely: rotor spins faster than dead/idle drive shaft.
                    e.LastTorqueNm = 0.0f;
                    a.SlipAngularVel = -dOmega;
                    a.TransmittedTorqueA = 0.0f;
                    a.CurrentTorqueNm = 0.0f;
                }
                continue;
            }

            // Case B: Gearbox ratio + efficiency multiplication.
            if (a.Kind == PowertrainNodeKind::Gearbox) {
                const float ratio = GetGearboxTotalRatio(a);
                if (std::fabs(ratio) <= 1e-4f) {
                    e.TwistAngleRad = 0.0f;
                    e.LastTorqueNm = 0.0f;
                    a.TransmittedTorqueA = 0.0f;
                    continue;
                }
                const float eff = ComputeEffectiveTorqueCap(a, subDt);
                const float outOmegaIdeal = a.Omega / ratio;
                const float dOmega = outOmegaIdeal - b.Omega;
                e.TwistAngleRad = std::clamp(e.TwistAngleRad + dOmega * subDt, -kMaxTwistRad, kMaxTwistRad);
                const float iaRef = SafeInertia(a.Inertia) * ratio * ratio;
                const float iRed = ReducedInertia(iaRef, b.Inertia);
                float k = e.Stiffness;
                float c = e.Damping;
                ClampSpringDamper(k, c, iRed, subDt);
                const float tauOut = k * e.TwistAngleRad + c * dOmega;
                ws.NetTorques[e.ToNode] += tauOut * eff;
                ws.NetTorques[e.FromNode] -= tauOut / ratio;
                e.LastTorqueNm = tauOut * eff;
                a.TransmittedTorqueA = tauOut * eff;
                a.CurrentTorqueNm = tauOut / ratio;
                continue;
            }

            // Case C: Differential output edges (Port 0 = A, Port 1 = B).
            if (a.Kind == PowertrainNodeKind::Differential) {
                const float diffRatio = (static_cast<DifferentialKind>(a.SubKind) == DifferentialKind::TransferCase && a.LowRangeActive)
                    ? std::max(0.1f, a.LowRangeRatio)
                    : 1.0f;
                const float eff = ComputeEffectiveTorqueCap(a, subDt);
                const float share = (e.FromPort == 0u)
                    ? std::clamp(a.FrontRearSplit, 0.05f, 0.95f)
                    : (1.0f - std::clamp(a.FrontRearSplit, 0.05f, 0.95f));
                const float idealOmega = a.Omega / diffRatio;
                const float dOmega = idealOmega - b.Omega;
                float& twist = (e.FromPort == 0u) ? ws.DiffTwistA[e.FromNode] : ws.DiffTwistB[e.FromNode];
                twist = std::clamp(twist + dOmega * subDt, -kMaxTwistRad, kMaxTwistRad);

                const float iaRef = SafeInertia(a.Inertia) * diffRatio * diffRatio * share;
                const float iRed = ReducedInertia(iaRef, b.Inertia);
                float k = e.Stiffness * share;
                float c = e.Damping * share;
                ClampSpringDamper(k, c, iRed, subDt);
                const float tauOut = (k * twist + c * dOmega);
                ws.NetTorques[e.ToNode] += tauOut * eff;
                ws.NetTorques[e.FromNode] -= tauOut / diffRatio;
                e.LastTorqueNm = tauOut * eff;
                if (e.FromPort == 0u) a.TransmittedTorqueA = tauOut * eff;
                else a.TransmittedTorqueB = tauOut * eff;
                continue;
            }

            // Case D: Compliant shaft / Driveshaft / generic link.
            const float dOmega = a.Omega - b.Omega;
            e.TwistAngleRad = std::clamp(e.TwistAngleRad + dOmega * subDt, -kMaxTwistRad, kMaxTwistRad);
            const float iRed = ReducedInertia(a.Inertia, b.Inertia);
            float k = (a.Kind == PowertrainNodeKind::Driveshaft) ? a.TorsionalStiffness : e.Stiffness;
            float c = (a.Kind == PowertrainNodeKind::Driveshaft) ? a.TorsionalDamping : e.Damping;
            ClampSpringDamper(k, c, iRed, subDt);
            const float tau = k * e.TwistAngleRad + c * dOmega;

            if (a.Kind == PowertrainNodeKind::Driveshaft && settings.AllowShear && std::fabs(tau) > a.MaxShaftTorqueNm) {
                a.IsSheared = 1u;
                e.TwistAngleRad = 0.0f;
                e.LastTorqueNm = 0.0f;
                continue;
            }

            ws.NetTorques[e.FromNode] -= tau;
            ws.NetTorques[e.ToNode] += tau;
            e.LastTorqueNm = tau;
            if (a.Kind == PowertrainNodeKind::Driveshaft) {
                a.CurrentTorqueNm = tau;
                a.TransmittedTorqueA = tau;
            }
        }

        // 3. Apply Differential LSD / Locked cross-axle coupling (conserves net carrier torque).
        for (std::size_t d = 0u; d < nodeCount; ++d) {
            PowertrainNode& diff = nodes[d];
            if (diff.Kind != PowertrainNodeKind::Differential) continue;
            const auto dKind = static_cast<DifferentialKind>(diff.SubKind);
            if (dKind == DifferentialKind::Open && !diff.LockDiff) continue;
            if (dKind == DifferentialKind::TransferCase && !diff.LockDiff && diff.LockFactor <= 1e-4f) continue;

            std::uint32_t outA = kInvalidPowertrainNode;
            std::uint32_t outB = kInvalidPowertrainNode;
            for (std::size_t eIdx = 0u; eIdx < edgeCount; ++eIdx) {
                const auto& e = edges[eIdx];
                if (!e.Active || e.FromNode != d || e.ToNode >= nodeCount) continue;
                if (e.FromPort == 0u) outA = e.ToNode;
                else if (e.FromPort == 1u) outB = e.ToNode;
            }
            if (outA == kInvalidPowertrainNode || outB == kInvalidPowertrainNode || outA == outB) continue;

            const float dOmega = nodes[outB].Omega - nodes[outA].Omega;
            const float iRed = ReducedInertia(nodes[outA].Inertia, nodes[outB].Inertia);
            float tauLock = 0.0f;
            if (dKind == DifferentialKind::Locked || diff.LockDiff) {
                ws.DiffLockTwist[d] = std::clamp(ws.DiffLockTwist[d] + dOmega * subDt, -kMaxTwistRad, kMaxTwistRad);
                float kLock = 8000.0f;
                float cLock = 200.0f;
                ClampSpringDamper(kLock, cLock, iRed, subDt);
                tauLock = kLock * ws.DiffLockTwist[d] + cLock * dOmega;
            } else {
                const float lock = std::clamp(diff.LockFactor, 0.0f, 1.0f);
                const float cMax = (0.35f * iRed) / subDt;
                const float biasCap = std::max(50.0f, (std::fabs(diff.TransmittedTorqueA) + std::fabs(diff.TransmittedTorqueB)) * std::max(1.0f, diff.BiasRatio));
                tauLock = std::clamp(lock * cMax * dOmega, -biasCap, biasCap);
            }
            ws.NetTorques[outA] += tauLock;
            ws.NetTorques[outB] -= tauLock;
        }

        // 4. Integrate angular velocities with viscous damping, external load torque, and coulomb brake clamp.
        for (std::size_t i = 0u; i < nodeCount; ++i) {
            PowertrainNode& n = nodes[i];
            const float invI = 1.0f / SafeInertia(n.Inertia);
            const float viscous = std::max(0.0f, n.ViscousDrag) * n.Omega;
            float net = ws.NetTorques[i] - viscous - n.ExternalLoadTorque;
            if (!std::isfinite(net)) net = 0.0f;

            n.Omega += net * invI * subDt;

            // Static coulomb brake clamp prevents sign-flip oscillation / creep at rest.
            if (n.BrakeTorque > 0.0f && std::isfinite(n.BrakeTorque)) {
                const float maxBrakeDelta = n.BrakeTorque * invI * subDt;
                if (std::fabs(n.Omega) <= maxBrakeDelta) {
                    n.Omega = 0.0f;
                } else {
                    n.Omega -= (n.Omega > 0.0f ? maxBrakeDelta : -maxBrakeDelta);
                }
            }

            if (!std::isfinite(n.Omega)) n.Omega = 0.0f;
            if (n.Kind == PowertrainNodeKind::PowerSource &&
                static_cast<PowerSourceKind>(n.SubKind) == PowerSourceKind::ICE &&
                n.Omega < 0.0f) {
                n.Omega = 0.0f;
            }
            n.Omega = std::clamp(n.Omega, -2500.0f, 2500.0f);
        }
    }
}

} // namespace KiteVehicle
