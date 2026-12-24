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

#include <Kite/AssetDSL.hpp>
#include <Kite/AssetTypes.hpp>
#include <Kite/AudioBusGraph.hpp>
#include <Kite/AudioEngine.hpp>
#include <Kite/AudioMixerSnapshot.hpp>
#include <Kite/Project.hpp>
#include <Kite/ProjectSerializer.hpp>
#include <Kite/ScriptableEntity.hpp>
#include <Kite/ScriptModule.hpp>
#include <Kite/SoundCue.hpp>
#include <Kite/SoundCueEvaluator.hpp>
#include <Kite/VoicePool.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

    int g_Failures = 0;

    void Check(bool cond, const char* msg) {
        if (!cond) {
            std::cerr << "[FAIL] " << msg << "\n";
            ++g_Failures;
        }
    }

    bool Approx(float a, float b, float eps = 1e-4f) {
        return std::fabs(a - b) <= eps;
    }

    void TestAssetTypeAndCodecRoundTrip() {
        Check(Kite::AssetTypeFromString("SoundCue") == Kite::AssetType::SoundCue, "AssetTypeFromString SoundCue");
        Check(std::string(Kite::AssetTypeToString(Kite::AssetType::SoundCue)) == "SoundCue", "AssetTypeToString SoundCue");
        Check(Kite::AssetDSL::StringToAssetKind("SoundCue") == Kite::AssetKind::SoundCue, "StringToAssetKind SoundCue");
        Check(Kite::AssetDSL::PeekAssetKind("SoundCue { name: \"Test\" }") == Kite::AssetKind::SoundCue, "PeekAssetKind SoundCue");

        Kite::SoundCueAsset cue{};
        cue.Name = "SC_Footstep";
        cue.Bus = "SFX";
        cue.Volume = 0.85f;
        cue.Pitch = 1.0f;
        cue.Spatialized = true;
        cue.Virtualize = true;
        cue.NoiseRadius = 12.0f;
        cue.NoiseLoudness = 0.75f;
        cue.RootNodeId = 1u;

        cue.Attenuation.Curve = Kite::AttenuationCurveKind::Custom;
        cue.Attenuation.InnerRadius = 2.0f;
        cue.Attenuation.MaxRadius = 40.0f;
        cue.Attenuation.GainPoints = { { 0.0f, 1.0f }, { 0.5f, 0.4f }, { 1.0f, 0.0f } };
        cue.Attenuation.LpfPoints = { { 0.0f, 20000.0f }, { 1.0f, 1500.0f } };

        cue.Concurrency.Group = "Footsteps";
        cue.Concurrency.MaxVoices = 4u;
        cue.Concurrency.StealPolicy = Kite::VoiceStealPolicy::Furthest;
        cue.Concurrency.Priority = 0.8f;

        Kite::SoundCueNode sw{};
        sw.Id = 1u; sw.Kind = Kite::SoundCueNodeKind::Switch; sw.SwitchParam = "Surface";
        sw.SwitchBranches = { { "Concrete", 2u }, { "Grass", 3u } };
        sw.Children = { 2u, 3u };

        Kite::SoundCueNode mod{};
        mod.Id = 2u; mod.Kind = Kite::SoundCueNodeKind::Modulator;
        mod.PitchMin = 0.9f; mod.PitchMax = 1.1f; mod.VolumeMin = 0.8f; mod.VolumeMax = 1.0f;
        mod.Children = { 4u };

        Kite::SoundCueNode rnd{};
        rnd.Id = 3u; rnd.Kind = Kite::SoundCueNodeKind::Random;
        rnd.Children = { 5u, 6u };

        Kite::SoundCueNode mix{};
        mix.Id = 4u; mix.Kind = Kite::SoundCueNodeKind::Mixer;
        mix.Children = { 5u, 6u };

        Kite::SoundCueNode w1{};
        w1.Id = 5u; w1.Kind = Kite::SoundCueNodeKind::WavePlayer; w1.ClipPath = "audio/step1.wav"; w1.Weight = 2.0f;

        Kite::SoundCueNode w2{};
        w2.Id = 6u; w2.Kind = Kite::SoundCueNodeKind::WavePlayer; w2.ClipPath = "audio/step2.wav"; w2.Weight = 1.0f;

        cue.Nodes = { sw, mod, rnd, mix, w1, w2 };

        std::vector<std::string> errors;
        Check(Kite::SoundCueCodec::Validate(cue, errors), "SoundCue valid graph passes validation");

        const std::string text = Kite::SoundCueCodec::SerializeText(cue);
        Kite::SoundCueAsset reparsed{};
        std::string parseErr;
        Check(Kite::SoundCueCodec::ParseText(text, reparsed, &parseErr), "SoundCue text re-parse succeeds");
        Check(reparsed.Name == "SC_Footstep", "SoundCue name round-trip");
        Check(reparsed.Concurrency.Group == "Footsteps" && reparsed.Concurrency.MaxVoices == 4u, "Concurrency round-trip");
        Check(reparsed.Concurrency.StealPolicy == Kite::VoiceStealPolicy::Furthest, "StealPolicy round-trip");
        Check(reparsed.Attenuation.Curve == Kite::AttenuationCurveKind::Custom, "Attenuation curve round-trip");
        Check(reparsed.Attenuation.GainPoints.size() == 3u, "GainPoints round-trip");
        Check(reparsed.Nodes.size() == 6u, "Nodes count round-trip");
        Check(Approx(reparsed.NoiseRadius, 12.0f), "NoiseRadius round-trip");

        // Binary KTDC SCUE round-trip
        const Kite::SHA256Digest key = Kite::SHA256Hasher::ComputeString("m61-test-key");
        std::vector<uint8_t> bin;
        std::string binErr;
        Check(Kite::SoundCueCodec::SerializeBinary(cue, key, bin, &binErr), "SoundCue KTDC SCUE serialize");
        Check(Kite::SoundCueCodec::IsSoundCueBinary(bin), "SoundCue binary magic detection");
        Kite::SoundCueAsset fromBin{};
        Check(Kite::SoundCueCodec::DeserializeBinary(bin, fromBin, &binErr), "SoundCue KTDC SCUE deserialize");
        Check(fromBin.Nodes.size() == 6u && fromBin.Name == cue.Name && fromBin.Bus == cue.Bus, "SoundCue binary round-trip fields");
        Check(fromBin.Attenuation.GainPoints.size() == 3u && fromBin.Attenuation.LpfPoints.size() == 2u, "SoundCue binary curves");
    }

    void TestValidatorRejectsInvalidGraphs() {
        Kite::SoundCueAsset empty{};
        std::vector<std::string> errors;
        Check(!Kite::SoundCueCodec::Validate(empty, errors), "Empty SoundCue rejected");

        // Cyclic graph: 1 -> 2 -> 1
        Kite::SoundCueAsset cyclic{};
        cyclic.RootNodeId = 1u;
        Kite::SoundCueNode n1{}; n1.Id = 1u; n1.Kind = Kite::SoundCueNodeKind::Sequence; n1.Children = { 2u };
        Kite::SoundCueNode n2{}; n2.Id = 2u; n2.Kind = Kite::SoundCueNodeKind::Sequence; n2.Children = { 1u };
        cyclic.Nodes = { n1, n2 };
        Check(!Kite::SoundCueCodec::Validate(cyclic, errors), "Cyclic SoundCue rejected");

        // Dangling child ref
        Kite::SoundCueAsset dangling{};
        dangling.RootNodeId = 1u;
        Kite::SoundCueNode d1{}; d1.Id = 1u; d1.Kind = Kite::SoundCueNodeKind::Mixer; d1.Children = { 99u };
        dangling.Nodes = { d1 };
        Check(!Kite::SoundCueCodec::Validate(dangling, errors), "Dangling SoundCue child rejected");
    }

    void TestEvaluatorDeterminismAndNodes() {
        Kite::SoundCueAsset seqCue{};
        seqCue.Name = "SC_Seq";
        seqCue.RootNodeId = 1u;
        Kite::SoundCueNode seq{}; seq.Id = 1u; seq.Kind = Kite::SoundCueNodeKind::Sequence; seq.Children = { 2u, 3u, 4u };
        Kite::SoundCueNode a{}; a.Id = 2u; a.Kind = Kite::SoundCueNodeKind::WavePlayer; a.ClipPath = "a.wav";
        Kite::SoundCueNode b{}; b.Id = 3u; b.Kind = Kite::SoundCueNodeKind::WavePlayer; b.ClipPath = "b.wav";
        Kite::SoundCueNode c{}; c.Id = 4u; c.Kind = Kite::SoundCueNodeKind::WavePlayer; c.ClipPath = "c.wav";
        seqCue.Nodes = { seq, a, b, c };

        Kite::SoundCueEvaluator eval(42ull);
        Kite::SoundCueEvalContext ctx{};
        Kite::SoundCueEvalResult r{};
        const char* expected[] = { "a.wav", "b.wav", "c.wav", "a.wav", "b.wav", "c.wav" };
        for (int i = 0; i < 6; ++i) {
            Check(eval.Evaluate(seqCue, ctx, r), "Sequence evaluate succeeds");
            Check(r.Layers.size() == 1u && r.Layers[0].ClipPath == expected[i], "Sequence round-robin order");
        }

        // Non-repeating Random across 100 plays
        Kite::SoundCueAsset rndCue = seqCue;
        rndCue.Name = "SC_Rnd";
        rndCue.Nodes[0].Kind = Kite::SoundCueNodeKind::Random;
        rndCue.Nodes[1].Weight = 3.0f;
        rndCue.Nodes[2].Weight = 1.0f;
        rndCue.Nodes[3].Weight = 1.0f;
        eval.ResetHistory();
        std::string prev;
        bool repeated = false;
        for (int i = 0; i < 100; ++i) {
            eval.Evaluate(rndCue, ctx, r);
            if (!prev.empty() && r.Layers[0].ClipPath == prev) repeated = true;
            prev = r.Layers[0].ClipPath;
        }
        Check(!repeated, "Random node never repeats back-to-back across 100 plays");

        // Determinism with explicit seed
        Kite::SoundCueAsset modCue{};
        modCue.Name = "SC_Mod";
        modCue.RootNodeId = 1u;
        Kite::SoundCueNode m{}; m.Id = 1u; m.Kind = Kite::SoundCueNodeKind::Modulator;
        m.PitchMin = 0.85f; m.PitchMax = 1.15f; m.VolumeMin = 0.7f; m.VolumeMax = 1.0f;
        m.Children = { 2u };
        Kite::SoundCueNode w{}; w.Id = 2u; w.Kind = Kite::SoundCueNodeKind::WavePlayer; w.ClipPath = "hit.wav";
        modCue.Nodes = { m, w };

        ctx.Seed = 123456ull;
        Kite::SoundCueEvalResult r1{}, r2{};
        eval.Evaluate(modCue, ctx, r1);
        eval.Evaluate(modCue, ctx, r2);
        Check(Approx(r1.Layers[0].Pitch, r2.Layers[0].Pitch) && Approx(r1.Layers[0].Gain, r2.Layers[0].Gain),
              "Modulator deterministic for fixed seed");
        Check(r1.Layers[0].Pitch >= 0.85f && r1.Layers[0].Pitch <= 1.15f, "Modulator pitch in bounds");
        Check(r1.Layers[0].Gain >= 0.7f && r1.Layers[0].Gain <= 1.0f, "Modulator volume in bounds");

        // Switch & Mixer
        Kite::SoundCueAsset swCue{};
        swCue.Name = "SC_Switch";
        swCue.RootNodeId = 1u;
        Kite::SoundCueNode swn{}; swn.Id = 1u; swn.Kind = Kite::SoundCueNodeKind::Switch; swn.SwitchParam = "Surface";
        swn.SwitchBranches = { { "Metal", 2u }, { "Wood", 3u } };
        swn.Children = { 2u, 3u };
        Kite::SoundCueNode mx{}; mx.Id = 2u; mx.Kind = Kite::SoundCueNodeKind::Mixer; mx.Children = { 4u, 5u };
        Kite::SoundCueNode wd{}; wd.Id = 3u; wd.Kind = Kite::SoundCueNodeKind::WavePlayer; wd.ClipPath = "wood.wav";
        Kite::SoundCueNode m1{}; m1.Id = 4u; m1.Kind = Kite::SoundCueNodeKind::WavePlayer; m1.ClipPath = "metal_ring.wav";
        Kite::SoundCueNode m2{}; m2.Id = 5u; m2.Kind = Kite::SoundCueNodeKind::WavePlayer; m2.ClipPath = "metal_clank.wav";
        swCue.Nodes = { swn, mx, wd, m1, m2 };

        ctx.SwitchParams["Surface"] = "Metal";
        eval.Evaluate(swCue, ctx, r);
        Check(r.Layers.size() == 2u, "Switch -> Mixer emits both layers");
        ctx.SwitchParams["Surface"] = "Wood";
        eval.Evaluate(swCue, ctx, r);
        Check(r.Layers.size() == 1u && r.Layers[0].ClipPath == "wood.wav", "Switch selects Wood branch");
    }

    void TestAttenuationCurves() {
        Kite::SoundCueAttenuation att{};
        att.InnerRadius = 2.0f;
        att.MaxRadius = 10.0f;
        att.Rolloff = 1.0f;

        for (auto curve : { Kite::AttenuationCurveKind::Linear,
                            Kite::AttenuationCurveKind::Logarithmic,
                            Kite::AttenuationCurveKind::InverseSquare }) {
            att.Curve = curve;
            Check(Approx(Kite::SoundCueEvaluator::SampleAttenuationGain(att, 0.0f), 1.0f), "Atten inside InnerRadius == 1");
            Check(Approx(Kite::SoundCueEvaluator::SampleAttenuationGain(att, 2.0f), 1.0f), "Atten at InnerRadius == 1");
            Check(Approx(Kite::SoundCueEvaluator::SampleAttenuationGain(att, 10.0f), 0.0f), "Atten at MaxRadius == 0");
            Check(Approx(Kite::SoundCueEvaluator::SampleAttenuationGain(att, 20.0f), 0.0f), "Atten beyond MaxRadius == 0");
            const float g4 = Kite::SoundCueEvaluator::SampleAttenuationGain(att, 4.0f);
            const float g8 = Kite::SoundCueEvaluator::SampleAttenuationGain(att, 8.0f);
            Check(g4 > g8 && g8 > 0.0f && g4 < 1.0f, "Atten monotonically decreases");
        }

        att.Curve = Kite::AttenuationCurveKind::Custom;
        att.GainPoints = { { 0.0f, 1.0f }, { 0.5f, 0.25f }, { 1.0f, 0.0f } };
        Check(Approx(Kite::SoundCueEvaluator::SampleAttenuationGain(att, 6.0f), 0.25f), "Custom curve midpoint");
        att.LpfPoints = { { 0.0f, 20000.0f }, { 1.0f, 1000.0f } };
        Check(Approx(Kite::SoundCueEvaluator::SampleAttenuationLpfHz(att, 6.0f), 10500.0f, 1.0f), "Custom LPF curve midpoint");
    }

    void TestVoicePoolStealing() {
        const uint64_t gHash = Kite::HashAudioName("SFX_Test");

        // RejectNew
        {
            Kite::VoicePool pool(8u);
            Kite::VoiceDescriptor d{};
            d.ConcurrencyGroupHash = gHash;
            d.GroupMaxVoices = 2u;
            d.StealPolicy = Kite::VoiceStealPolicy::RejectNew;
            Kite::VoiceHandle h1{}, h2{}, h3{};
            Check(pool.Acquire(d, h1) && pool.Acquire(d, h2), "RejectNew fills up to MaxVoices");
            Check(!pool.Acquire(d, h3), "RejectNew rejects beyond MaxVoices");
            Check(pool.GetTotalRejectedCount() == 1ull, "RejectNew increments rejected counter");
        }

        // Quietest
        {
            Kite::VoicePool pool(8u);
            Kite::VoiceDescriptor d{};
            d.ConcurrencyGroupHash = gHash;
            d.GroupMaxVoices = 2u;
            d.StealPolicy = Kite::VoiceStealPolicy::Quietest;
            Kite::VoiceHandle hLoud{}, hQuiet{}, hNew{};
            d.EffectiveGain = 0.9f; Check(pool.Acquire(d, hLoud), "Acquire loud");
            d.EffectiveGain = 0.2f; Check(pool.Acquire(d, hQuiet), "Acquire quiet");
            d.EffectiveGain = 0.6f; Check(pool.Acquire(d, hNew), "Steal quietest");
            Check(pool.IsValid(hLoud) && !pool.IsValid(hQuiet) && pool.IsValid(hNew), "Quietest evicted quiet handle");
        }

        // Oldest
        {
            Kite::VoicePool pool(8u);
            Kite::VoiceDescriptor d{};
            d.ConcurrencyGroupHash = gHash;
            d.GroupMaxVoices = 2u;
            d.StealPolicy = Kite::VoiceStealPolicy::Oldest;
            Kite::VoiceHandle hOld{}, hMid{}, hNew{};
            Check(pool.Acquire(d, hOld) && pool.Acquire(d, hMid) && pool.Acquire(d, hNew), "Oldest steal");
            Check(!pool.IsValid(hOld) && pool.IsValid(hMid) && pool.IsValid(hNew), "Oldest evicted first handle");
        }

        // Furthest
        {
            Kite::VoicePool pool(8u);
            Kite::VoiceDescriptor d{};
            d.ConcurrencyGroupHash = gHash;
            d.GroupMaxVoices = 2u;
            d.StealPolicy = Kite::VoiceStealPolicy::Furthest;
            Kite::VoiceHandle hNear{}, hFar{}, hNew{};
            d.DistanceToListener = 5.0f; Check(pool.Acquire(d, hNear), "Acquire near");
            d.DistanceToListener = 40.0f; Check(pool.Acquire(d, hFar), "Acquire far");
            d.DistanceToListener = 12.0f; Check(pool.Acquire(d, hNew), "Steal furthest");
            Check(pool.IsValid(hNear) && !pool.IsValid(hFar) && pool.IsValid(hNew), "Furthest evicted far handle");
        }

        // Rapid reuse stability (1,000 acquire/release cycles)
        {
            Kite::VoicePool pool(16u);
            Kite::VoiceDescriptor d{};
            d.ConcurrencyGroupHash = gHash;
            d.GroupMaxVoices = 16u;
            for (int i = 0; i < 1000; ++i) {
                Kite::VoiceHandle h{};
                Check(pool.Acquire(d, h), "Pool reuse acquire");
                Check(pool.Release(h), "Pool reuse release");
            }
            Check(pool.GetActiveVoiceCount() == 0u, "Pool empty after 1000 cycles");
        }
    }

    void TestBusGraphDSPAndNoDevice() {
        static_assert(Kite::KITE_SCRIPT_ABI_VERSION == 5, "M61 must preserve Script ABI v5");

        Kite::AudioEngineSpecification spec{};
        spec.SampleRate = 48000u;
        spec.Channels = 2u;
        spec.MasterVolume = 0.8f;
        spec.MaxActiveVoices = 32u;
        spec.NoDevice = true;
        spec.HeadlessSafe = true;
        spec.BusDefaults = { { "UI", "Master", 0.5f } };

        Check(Kite::AudioEngine::Init(spec), "AudioEngine::Init NoDevice succeeds");
        auto& graph = Kite::AudioEngine::GetBusGraph();
        Check(graph.HasBus("Master") && graph.HasBus("SFX") && graph.HasBus("Music") &&
              graph.HasBus("Voice") && graph.HasBus("Ambience") && graph.HasBus("UI"),
              "Built-in and custom bus created");

        const int32_t weaponsIdx = graph.AddBus("Weapons", "SFX");
        Check(weaponsIdx >= 0, "Custom sub-bus Weapons under SFX created");
        Check(graph.SetBusVolume("SFX", 0.5f), "Set SFX volume");
        Check(graph.SetBusVolume("Weapons", 0.5f), "Set Weapons volume");
        const auto* wBus = graph.GetBus("Weapons");
        Check(wBus && Approx(wBus->EffectiveGain, 0.8f * 0.5f * 0.5f, 1e-3f), "Hierarchical bus gain multiplies");

        // Mute & Solo
        graph.SetBusMuted("SFX", true);
        Check(Approx(graph.GetBus("SFX")->EffectiveGain, 0.0f), "Mute zeroes SFX gain");
        graph.SetBusMuted("SFX", false);
        graph.SetBusSolo("Music", true);
        Check(graph.GetBus("Music")->EffectiveGain > 0.0f && Approx(graph.GetBus("SFX")->EffectiveGain, 0.0f),
              "Solo isolates Music bus");
        graph.SetBusSolo("Music", false);

        auto writeToneWav = [](const std::filesystem::path& path) {
            constexpr uint32_t sampleRate = 48000u;
            constexpr uint16_t channels = 2u;
            constexpr uint16_t bitsPerSample = 16u;
            constexpr uint32_t frames = 4800u; // 0.1s
            const uint32_t dataSize = frames * channels * (bitsPerSample / 8u);
            const uint32_t riffSize = 36u + dataSize;
            const uint32_t byteRate = sampleRate * channels * (bitsPerSample / 8u);
            const uint16_t blockAlign = channels * (bitsPerSample / 8u);
            const uint32_t fmtSize = 16u;
            const uint16_t audioFmt = 1u;

            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write("RIFF", 4);
            out.write(reinterpret_cast<const char*>(&riffSize), 4);
            out.write("WAVEfmt ", 8);
            out.write(reinterpret_cast<const char*>(&fmtSize), 4);
            out.write(reinterpret_cast<const char*>(&audioFmt), 2);
            out.write(reinterpret_cast<const char*>(&channels), 2);
            out.write(reinterpret_cast<const char*>(&sampleRate), 4);
            out.write(reinterpret_cast<const char*>(&byteRate), 4);
            out.write(reinterpret_cast<const char*>(&blockAlign), 2);
            out.write(reinterpret_cast<const char*>(&bitsPerSample), 2);
            out.write("data", 4);
            out.write(reinterpret_cast<const char*>(&dataSize), 4);
            for (uint32_t i = 0; i < frames; ++i) {
                const double t = static_cast<double>(i) / static_cast<double>(sampleRate);
                const int16_t s = static_cast<int16_t>(std::sin(2.0 * 3.14159265358979323846 * 440.0 * t) * 16384.0);
                out.write(reinterpret_cast<const char*>(&s), 2);
                out.write(reinterpret_cast<const char*>(&s), 2);
            }
        };

        auto measurePeak = []() {
            std::vector<float> pcm(2048 * 2, 0.0f);
            uint64_t framesRead = 0;
            if (!Kite::AudioEngine::ReadPCMFrames(pcm.data(), 2048, &framesRead) || framesRead != 2048) {
                return -1.0f;
            }
            float peak = 0.0f;
            for (float v : pcm) peak = std::max(peak, std::fabs(v));
            return peak;
        };

        const std::filesystem::path tonePath = std::filesystem::temp_directory_path() / "kite_m61_tone.wav";
        if (!Kite::AudioEngine::IsHeadless()) {
            writeToneWav(tonePath);
            graph.SetBusVolume("SFX", 1.0f);
            Kite::AudioEngine::PlayOneShot(tonePath.string(), 1.0f, 1.0f);
            const float peakDefault = measurePeak();
            Check(peakDefault > 0.05f, "Default bus graph outputs audible non-zero PCM");
            // Drain remaining tone frames before active DSP check.
            std::vector<float> drain(4096 * 2, 0.0f);
            uint64_t drained = 0;
            Kite::AudioEngine::ReadPCMFrames(drain.data(), 4096, &drained);
        }

        // DSP configuration
        Kite::AudioBusDSPSettings dsp{};
        dsp.LpfEnabled = true; dsp.LpfCutoffHz = 1200.0f;
        dsp.HpfEnabled = true; dsp.HpfCutoffHz = 180.0f;
        dsp.DelayEnabled = true; dsp.DelayWetMix = 0.25f; dsp.DelayDecay = 0.4f;
        Check(graph.SetBusDSP("SFX", dsp), "SetBusDSP succeeds");
        Check(Approx(graph.GetBus("SFX")->EffectiveLpfCutoffHz, 1200.0f, 1.0f), "LPF cutoff applied");
        Check(Approx(graph.GetBus("SFX")->EffectiveHpfCutoffHz, 180.0f, 1.0f), "HPF cutoff applied");

        if (!Kite::AudioEngine::IsHeadless()) {
            std::vector<float> pcm(256 * 2, 0.0f);
            uint64_t framesRead = 0;
            Check(Kite::AudioEngine::ReadPCMFrames(pcm.data(), 256, &framesRead) && framesRead == 256,
                  "ReadPCMFrames works with active bus DSP graph in NoDevice mode");
            Kite::AudioEngine::PlayOneShot(tonePath.string(), 1.0f, 1.0f);
            const float peakDsp = measurePeak();
            Check(peakDsp > 0.05f, "Active DSP bus graph outputs audible non-zero PCM");
            std::error_code ec;
            std::filesystem::remove(tonePath, ec);
        }

        Kite::AudioEngine::Shutdown();
    }

    void TestSnapshotsAndSidechainDucking() {
        Kite::AudioBusGraph graph;
        graph.Initialize(nullptr, 48000u, 2u);
        Kite::AudioMixerController mixer;

        Check(mixer.PushSnapshot("Underwater", 1.0f), "Push Underwater snapshot");
        // Advance halfway -> should be smoothly interpolated between neutral (1.0 / 20000Hz) and target (0.65 / 900Hz)
        mixer.Tick(0.5f, graph);
        const float midGain = graph.GetBus("SFX")->SnapshotGainMultiplier;
        const float midLpf = graph.GetBus("SFX")->EffectiveLpfCutoffHz;
        Check(midGain < 0.99f && midGain > 0.66f, "Snapshot gain crossfades smoothly at midpoint");
        Check(midLpf < 19000.0f && midLpf > 950.0f, "Snapshot LPF crossfades smoothly at midpoint");

        mixer.Tick(0.6f, graph);
        Check(Approx(graph.GetBus("SFX")->SnapshotGainMultiplier, 0.65f, 1e-3f), "Snapshot gain converges");
        Check(Approx(graph.GetBus("SFX")->EffectiveLpfCutoffHz, 900.0f, 5.0f), "Snapshot LPF converges");

        Check(mixer.PopSnapshot(0.5f), "Pop back to Gameplay");
        mixer.Tick(0.6f, graph);
        Check(Approx(graph.GetBus("SFX")->SnapshotGainMultiplier, 1.0f, 1e-3f), "Popped snapshot restores neutral gain");

        // Sidechain ducking: Voice triggers ducking on Music
        mixer.ClearSidechainRules();
        mixer.AddSidechainRule({ "Voice", "Music", 0.1f, 0.25f, 0.05f, 0.2f, 0.2f });
        graph.SetBusActivityLevel("Voice", 0.8f);
        for (int i = 0; i < 10; ++i) mixer.Tick(0.05f, graph);
        Check(graph.GetBus("Music")->DuckGain < 0.35f, "Sidechain ducking attacks Music when Voice active");

        // Drop voice level -> hold keeps Music ducked briefly, then release recovers
        graph.SetBusActivityLevel("Voice", 0.0f);
        graph.GetBus("Voice")->PeakMeterLinear = 0.0f;
        mixer.Tick(0.1f, graph);
        Check(graph.GetBus("Music")->DuckGain < 0.35f, "Sidechain hold keeps Music ducked");
        for (int i = 0; i < 30; ++i) mixer.Tick(0.05f, graph);
        Check(graph.GetBus("Music")->DuckGain > 0.9f, "Sidechain release restores Music gain");
    }

    void TestProjectAudioSettingsPersistence() {
        auto proj = Kite::Project::CreateUntitled();
        auto& cfg = proj->GetConfig();
        cfg.Name = "M61AudioTestProj";
        cfg.HasAuthoredAudioSettings = true;
        cfg.AudioSettings.SampleRate = 44100u;
        cfg.AudioSettings.Channels = 2u;
        cfg.AudioSettings.MasterVolume = 0.72f;
        cfg.AudioSettings.MaxActiveVoices = 96u;
        cfg.AudioSettings.MaxOcclusionQueriesPerTick = 12u;
        cfg.AudioSettings.DopplerFactor = 1.35f;
        cfg.AudioSettings.DefaultSurfaceAudioTablePath = "audio/SurfaceTable.kiteasset";
        cfg.AudioSettings.BusDefaults = {
            { "SFX", "Master", 0.85f },
            { "Weapons", "SFX", 0.9f }
        };

        const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "kite_m61_proj_test";
        std::filesystem::create_directories(tmpDir);
        const std::filesystem::path projPath = tmpDir / "TestAudio.kiteproj";

        Kite::ProjectSerializer ser(proj);
        Check(ser.Serialize(projPath), "ProjectSerializer saves Audio.yaml");
        Check(std::filesystem::exists(tmpDir / "Config" / "Audio.yaml"), "Config/Audio.yaml created");

        auto loaded = Kite::Project::CreateUntitled();
        Kite::ProjectSerializer deser(loaded);
        Check(deser.Deserialize(projPath), "ProjectSerializer loads Audio.yaml");
        const auto& las = loaded->GetConfig().AudioSettings;
        Check(las.SampleRate == 44100u && las.MaxActiveVoices == 96u && las.MaxOcclusionQueriesPerTick == 12u,
              "ProjectAudioSettings integers round-trip");
        Check(Approx(las.MasterVolume, 0.72f, 1e-3f) && Approx(las.DopplerFactor, 1.35f, 1e-3f),
              "ProjectAudioSettings floats round-trip");
        Check(las.DefaultSurfaceAudioTablePath == "audio/SurfaceTable.kiteasset", "SurfaceAudioTablePath round-trip");
        Check(las.BusDefaults.size() == 2u && las.BusDefaults[1].Name == "Weapons" && las.BusDefaults[1].Parent == "SFX",
              "BusDefaults round-trip");

        std::error_code ec;
        std::filesystem::remove_all(tmpDir, ec);
    }

} // namespace

int main() {
    TestAssetTypeAndCodecRoundTrip();
    TestValidatorRejectsInvalidGraphs();
    TestEvaluatorDeterminismAndNodes();
    TestAttenuationCurves();
    TestVoicePoolStealing();
    TestBusGraphDSPAndNoDevice();
    TestSnapshotsAndSidechainDucking();
    TestProjectAudioSettingsPersistence();

    if (g_Failures == 0) {
        std::cout << "[PASS] KiteM61SoundCueAndVoiceTests (Wave 1 + Wave 2)\n";
        return 0;
    }
    std::cerr << "[FAIL] KiteM61SoundCueAndVoiceTests failures=" << g_Failures << "\n";
    return 1;
}
