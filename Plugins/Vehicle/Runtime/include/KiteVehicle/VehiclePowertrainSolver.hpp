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

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace KiteVehicle {

inline constexpr std::uint32_t kInvalidPowertrainNode = 0xFFFFFFFFu;
inline constexpr std::uint32_t kMaxPowertrainGearRatios = 10u;
inline constexpr std::uint32_t kTorqueCurvePoints = 8u;
inline constexpr float kRadPerSecToRpm = 60.0f / 6.28318530718f;
inline constexpr float kRpmToRadPerSec = 6.28318530718f / 60.0f;

enum class PowertrainNodeKind : std::uint8_t {
    PowerSource = 0,
    Clutch = 1,
    Gearbox = 2,
    Differential = 3,
    Driveshaft = 4,
    LoadSink = 5,
    FreewheelingClutch = 6
};

enum class PowerSourceKind : std::uint8_t {
    ICE = 0,
    Electric = 1
};

enum class DifferentialKind : std::uint8_t {
    Open = 0,
    LimitedSlip = 1,
    Locked = 2,
    TransferCase = 3
};

enum class LoadSinkKind : std::uint8_t {
    WheelLoad = 0,
    TrackLoad = 1,
    ActuatorLoad = 2
};

struct PowertrainNode {
    PowertrainNodeKind Kind = PowertrainNodeKind::LoadSink;
    std::uint8_t SubKind = 0u;
    std::uint8_t IsRunning = 1u;
    std::uint8_t IsStalled = 0u;
    std::uint8_t IsSheared = 0u;
    std::uint8_t LowRangeActive = 0u;
    std::uint8_t LockDiff = 0u;
    std::uint8_t Reserved = 0u;

    // Rotational dynamics state
    float Inertia = 0.5f;             // kg*m^2 (> 0.01)
    float Omega = 0.0f;               // rad/s
    float ViscousDrag = 0.05f;        // N*m/(rad/s)
    float ExternalLoadTorque = 0.0f;  // Opposing torque applied by ground/actuator/brake (N*m, opposes Omega or signed)
    float BrakeTorque = 0.0f;         // Non-negative coulomb braking torque (>= 0 N*m)

    // PowerSource parameters
    float Throttle = 0.0f;            // [-1..1] (negative requests regen on Electric)
    float MaxTorqueNm = 350.0f;
    float IdleRpm = 900.0f;
    float PeakTorqueRpm = 4200.0f;
    float RedlineRpm = 7000.0f;
    float StallRpm = 450.0f;
    float EngineBrakingNm = 35.0f;
    float RegenEfficiency = 0.8f;
    float TorqueCurve[kTorqueCurvePoints] = { 0.55f, 0.72f, 0.88f, 1.0f, 0.98f, 0.90f, 0.78f, 0.55f };

    // Clutch parameters
    float ClutchEngagement = 1.0f;    // [0..1]
    float SlipAngularVel = 0.0f;      // |omega_in - omega_out|

    // Gearbox parameters
    std::int32_t CurrentGear = 1;     // -1=R, 0=N, 1..GearCount
    std::int32_t TargetGear = 1;
    std::uint32_t GearCount = 5u;
    float ReverseRatio = -3.4f;
    float GearRatios[kMaxPowertrainGearRatios] = { 3.5f, 2.2f, 1.5f, 1.1f, 0.85f, 0.68f, 0.55f, 0.45f, 0.38f, 0.32f };
    float FinalDriveRatio = 3.9f;
    float LowRangeRatio = 2.0f;
    float Efficiency = 0.95f;
    float ShiftDurationSec = 0.18f;
    float ShiftTimerSec = 0.0f;

    // Differential parameters
    float FrontRearSplit = 0.5f;      // Port A share (Port B gets 1 - FrontRearSplit)
    float LockFactor = 0.0f;          // [0..1] LSD viscous/torsen locking
    float BiasRatio = 2.0f;           // LSD torque bias ratio

    // Driveshaft shear parameters
    float MinLength = 0.2f;
    float MaxLength = 2.5f;
    float MaxShaftAngleDeg = 35.0f;
    float MaxShaftTorqueNm = 4000.0f;
    float CurrentLength = 1.0f;
    float CurrentGimbalAngleDeg = 0.0f;
    float TorsionalStiffness = 12000.0f;
    float TorsionalDamping = 250.0f;

    // Telemetry outputs
    float CurrentTorqueNm = 0.0f;
    float TransmittedTorqueA = 0.0f;
    float TransmittedTorqueB = 0.0f;
    float PowerOutputKw = 0.0f;
    float FuelDemandRate = 0.0f;
    float RegenPowerKw = 0.0f;
};

struct PowertrainEdge {
    std::uint32_t FromNode = kInvalidPowertrainNode;
    std::uint32_t ToNode = kInvalidPowertrainNode;
    std::uint8_t FromPort = 0u; // 0 = OutA (or single output), 1 = OutB (Differential second output)
    std::uint8_t Active = 1u;
    std::uint8_t Reserved[2]{};
    float Stiffness = 12000.0f;
    float Damping = 250.0f;
    float TwistAngleRad = 0.0f;
    float LastTorqueNm = 0.0f;
};

struct PowertrainStepSettings {
    float DeltaTime = 1.0f / 60.0f;
    std::uint32_t SubSteps = 6u;      // Clamped [1..16], recommended 4..8
    bool ArcadeAssist = true;         // Enables anti-stall auto-clutch and auto-shift hysteresis
    bool AllowShear = true;
};

struct PowertrainWorkspace {
    std::vector<float> NetTorques;
    std::vector<float> DiffTwistA;
    std::vector<float> DiffTwistB;
    std::vector<float> DiffLockTwist;

    void Reserve(std::size_t nodeCount) {
        if (NetTorques.capacity() < nodeCount) NetTorques.reserve(nodeCount);
        if (DiffTwistA.capacity() < nodeCount) DiffTwistA.reserve(nodeCount);
        if (DiffTwistB.capacity() < nodeCount) DiffTwistB.reserve(nodeCount);
        if (DiffLockTwist.capacity() < nodeCount) DiffLockTwist.reserve(nodeCount);
    }
};

// Pure zero-allocation (after workspace.Reserve) sub-stepped 1D rotational graph solver.
// Handles trees and arbitrary closed cycles (dual engines, locked 4x4 loops) stably.
void StepPowertrainGraph(PowertrainNode* nodes,
                         std::size_t nodeCount,
                         PowertrainEdge* edges,
                         std::size_t edgeCount,
                         const PowertrainStepSettings& settings,
                         PowertrainWorkspace& workspace) noexcept;

// Computes current effective ratio of a Gearbox node (0 in neutral or mid-shift).
float GetGearboxTotalRatio(const PowertrainNode& gearbox) noexcept;

// Computes normalized ICE torque curve sample [0..1] for a given RPM.
float SamplePowerSourceTorqueFactor(const PowertrainNode& src, float rpm) noexcept;

// Computes 3D telescoping cardan shaft length and max U-joint yoke angle (degrees).
void ComputeDriveshaftGeometry(const float srcWorldPos[3],
                               const float srcWorldAxis[3],
                               const float dstWorldPos[3],
                               const float dstWorldAxis[3],
                               float& outLength,
                               float& outMaxGimbalAngleDeg) noexcept;

} // namespace KiteVehicle
