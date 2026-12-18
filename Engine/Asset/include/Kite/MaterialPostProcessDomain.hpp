#pragma once
#include <Kite/Export.hpp>
#include <Kite/MaterialGraph.hpp>
#include <Kite/MaterialGraphHLSL.hpp>
#include <cstdint>
#include <string>
#include <string_view>

namespace Kite {

    enum class MaterialSceneTextureId : uint8_t {
        PostProcessInput0 = 0,
        SceneColor        = 1,
        SceneDepth        = 2,
        WorldNormal       = 3,
        BaseColor         = 4,
        Roughness         = 5,
        Metallic          = 6,
        ShadingModel      = 7,
        Velocity          = 8,
        CustomDepth       = 9,
        CustomStencil     = 10,
        Count             = 11
    };

    inline constexpr uint32_t MaterialSceneTextureBit(MaterialSceneTextureId id) noexcept {
        return 1u << static_cast<uint32_t>(id);
    }

    KITE_API bool TryParseMaterialSceneTextureId(std::string_view name, MaterialSceneTextureId& outId);
    KITE_API std::string_view MaterialSceneTextureIdToString(MaterialSceneTextureId id);

    inline bool IsGBufferSceneTextureId(MaterialSceneTextureId id) noexcept {
        return id == MaterialSceneTextureId::BaseColor ||
               id == MaterialSceneTextureId::Roughness ||
               id == MaterialSceneTextureId::Metallic ||
               id == MaterialSceneTextureId::ShadingModel;
    }

    inline bool RequiresNormalSceneTextureId(MaterialSceneTextureId id) noexcept {
        return id == MaterialSceneTextureId::WorldNormal;
    }

    KITE_API void AnalyzePostProcessSceneTextures(const MaterialGraphDocument& document,
                                                  uint32_t& outMask,
                                                  uint32_t& outErrorMask);
    KITE_API void AnalyzePostProcessSceneTexturesFromIR(const MaterialGraphIR& ir,
                                                        uint32_t& outMask,
                                                        uint32_t& outErrorMask);

    KITE_API bool IsSceneTextureAvailableAtLocation(MaterialSceneTextureId id,
                                                    std::string_view location,
                                                    bool isVisibilityRoute,
                                                    bool hasScreenNormal,
                                                    bool hasVelocity,
                                                    std::string* outReason = nullptr);

    KITE_API bool ValidatePostProcessSceneTextures(const MaterialGraphDocument& document,
                                                   bool isVisibilityRoute,
                                                   bool hasScreenNormal,
                                                   bool hasVelocity,
                                                   MaterialGraphDiagnostic* outError = nullptr);

    void RegisterPostProcessMaterialNodes(MaterialNodeRegistry& registry);
    void RegisterPostProcessMaterialLowerings(MaterialHLSLRegistry& registry);

} // namespace Kite
