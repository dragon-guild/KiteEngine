#include <Kite/MaterialDebugViewTelemetry.hpp>
#include <Kite/RHI/RHIShader.hpp>

namespace Kite {

    std::string MaterialShaderComplexityStats::FormatDisplay() const {
        if (!Available) {
            return "unavailable";
        }
        return std::to_string(InstructionCount) + " (" +
               (SourceLabel.empty() ? CounterKind : SourceLabel) + ")";
    }

    MaterialShaderComplexityStats ExtractMaterialShaderComplexity(
        const RHI::RHIShaderBytecode& bytecode) {
        MaterialShaderComplexityStats out{};
        if (!bytecode.IsValid()) {
            out.Available = false;
            out.SourceLabel = "unavailable";
            return out;
        }
        const RHI::RHIShaderBytecodeStats stats =
            RHI::RHIShaderCompiler::InspectBytecodeStats(bytecode);
        out.Available = stats.InstructionStatsAvailable;
        out.InstructionCount = stats.InstructionStatsAvailable ? stats.InstructionCount : 0u;
        out.TextureSampleInstructions = stats.InstructionStatsAvailable ? stats.TextureSampleInstructions : 0u;
        out.CounterKind = stats.InstructionCounterKind;
        if (!stats.InstructionStatsAvailable) {
            out.SourceLabel = "unavailable";
        } else if (bytecode.Format == RHI::RHIShaderFormat::DXIL) {
            out.SourceLabel = "DXIL reflection";
        } else if (bytecode.Format == RHI::RHIShaderFormat::SPIRV) {
            out.SourceLabel = "SPIR-V IR ops reflection";
        } else {
            out.SourceLabel = stats.InstructionCounterKind.empty()
                ? "shader reflection"
                : (stats.InstructionCounterKind + " reflection");
        }
        return out;
    }

} // namespace Kite
