# M53 S28 — Hero Gallery Acceptance & Artist Review Log

- **Checkpoint:** `S28` (Wave 6)
- **Hardware:** NVIDIA GeForce RTX 3070 / Core i5-13400 / Windows 11
- **Backends:** Direct3D 12 + Vulkan 1.3 (Validation Enabled)
- **Report JSON:** [`s28_hero_gallery_report.json`](s28_hero_gallery_report.json)
- **Manifest:** [`s01_hero_manifest.json`](s01_hero_manifest.json)
- **UE5 Side-by-Side Comparison:** `unavailable` (no reproducible matched UE5 setup configured in this environment)
- **Manual Human Artist Review:** `NOT RUN` (automated headless GPU acceptance checks passed; visual sign-off by a human artist pending)

## Automated §10 Gate Results

| Gate | Threshold | Measured | Status |
|---|---|---|---|
| White furnace conservation | `[0.97, 1.00]` (energy <= 1.0) | `[1.0000, 1.0000]` | PASS |
| Subsurface Burley radius parity | `<= 10%` error | `0.3341%` | PASS |
| Hair Marschner lobe parity | `<= 1.0°` peak / `<= 5.0%` energy | `0.0000°` / `0.0000%` | PASS |
| Legacy GBuffer meta parity (0–5) | `0` diff | exact (`true`) | PASS |
| Direct3D 12 validation | `0` `[NRI Error]` | `0` | PASS |
| Vulkan validation | `0` `[NRI Error]` | `0` | PASS |

## Per-Hero Cross-Backend Results (`256×256` Headless RenderService)

| Hero ID | Domain | Shading Model | Builtin Master | PSNR (D3D12 vs Vulkan) | SSIM | Lit Pixels (D3D12/VK) | Human Review |
|---|---|---|---|---:|---:|---:|---|
| `skin_head` | `Surface` | `SubsurfaceProfile` | `M_Skin` | `79.33 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `hero_eye` | `Surface` | `Eye` | `M_Eye` | `61.05 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `hair_cards` | `Surface` | `Hair` | `M_Hair` | `62.87 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `car_paint_flakes` | `Surface` | `ClearCoat` | `M_StandardPBR` | `52.38 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `thin_glass_bottle` | `Surface` | `ThinTranslucent` | `M_ThinGlass` | `66.09 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `wet_asphalt_decals` | `DeferredDecal` | `DefaultLit` | `M_StandardPBR` | `61.57 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `layered_rock_moss_16tex` | `Surface` | `DefaultLit` | `M_StandardPBR` | `77.05 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `single_layer_water_pool` | `Surface` | `SingleLayerWater` | `M_SingleLayerWater` | `63.68 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `velvet_cloth` | `Surface` | `Cloth` | `M_StandardPBR` | `85.27 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
| `stencil_outline_window_light` | `PostProcess` | `Unlit` | `M_StandardPBR` | `74.33 dB` | `1.0000` | `49048 / 49048` | `NOT RUN` |
