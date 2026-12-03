// STATUS: Color and 3D depth-relief pixel shader for Skyrim's ISLocalMap pass.
//   g_radarSnapshot (via SetRadarSnapshot / exported LME_SetRadarSnapshot): optional flag set by
//   Custom Map Markers around Mini Radar snapshots so radar keeps the color look without 3D shading,
//   while Inspect and the Map menu local map render with 3D shading. No dependency on CMM.
#include "LocalMapLookShader.h"
#include "Settings.h"

#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <Windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <string>

#pragma comment(lib, "d3dcompiler.lib")

namespace LocalMapLookShader {
    using Microsoft::WRL::ComPtr;

    namespace {
        // effects index of BSImagespaceShaderLocalMap on SE and AE. CommonLib's 101 is the VR value.
        constexpr std::uint32_t kLocalMapEffectIndex = 98;

        constexpr char kColorShaderSource[] = R"(
            struct PS_INPUT { float4 Position : SV_POSITION0; float2 TexCoord : TEXCOORD0; };
            struct PS_OUTPUT { float4 Color : SV_Target0; };

            SamplerState ImageSampler : register(s0);
            Texture2D<float4> ImageTex : register(t0);

            cbuffer PerGeometry : register(b2) { float4 TexelSize : packoffset(c0); };

            Texture2D<float> DepthTex : register(t4);
            cbuffer Relief : register(b4) { float4 ReliefFrame; float4 ReliefOptions; };

            static const float3 luma = float3(0.2126, 0.7152, 0.0722);
            static const float EDGE_FLOOR = 0.03;
            static const float EDGE_FULL = 0.33;
            static const float BORDER_FADE = 0.15;

            static const int RELIEF_STEP = 2;
            static const float3 RELIEF_LIGHT = float3(-0.577, -0.577, 0.577);

            static const float SUN_SLOPE = 0.7;
            static const float SHADOW_REACH = 700;
            static const int SHADOW_STEPS = 8;
            static const float SHADOW_SOFTNESS = 60;
            static const float SHADOW_DARKNESS = 0.6;
            static const float CONTACT_REACH = 120;
            static const float CONTACT_DARKNESS = 0.5;

            float DepthAt(int2 p) { return DepthTex.Load(int3(p, 0)); }

            float HeightAt(int2 p, int2 last) { return (1 - DepthAt(clamp(p, int2(0, 0), last))) * ReliefFrame.x; }

            float CastShadow(int2 p, int2 last, float2 texelWorld, float h0)
            {
                const float2 toLight = normalize(RELIEF_LIGHT.xy);
                float shadow = 0;
                [unroll] for (int i = 1; i <= SHADOW_STEPS; ++i) {
                    float dist = SHADOW_REACH * i / SHADOW_STEPS;
                    int2 q = p + int2(round(toLight * dist / texelWorld));
                    float above = HeightAt(q, last) - (h0 + dist * SUN_SLOPE);
                    float fade = 1 - 0.5 * i / SHADOW_STEPS;
                    shadow = max(shadow, saturate(above / SHADOW_SOFTNESS) * fade);
                }
                return shadow;
            }

            float ContactShade(int2 p, int2 last, float2 texelWorld, float h0)
            {
                static const float2 dirs[4] = { float2(0.707, 0.707), float2(-0.707, 0.707),
                    float2(0.707, -0.707), float2(-0.707, -0.707) };
                float occlusion = 0;
                [unroll] for (int i = 0; i < 4; ++i) {
                    int2 q = p + int2(round(dirs[i] * CONTACT_REACH / texelWorld));
                    occlusion += saturate((HeightAt(q, last) - h0) / CONTACT_REACH);
                }
                return occlusion / 4;
            }

            float Relief(float2 uv)
            {
                if (ReliefFrame.w < 0.5 || ReliefFrame.y <= 0 || ReliefFrame.z <= 0)
                    return 1;
                float2 mapSize;
                ImageTex.GetDimensions(mapSize.x, mapSize.y);
                int2 p = int2(uv * mapSize);
                float l = DepthAt(p + int2(-RELIEF_STEP, 0)), r = DepthAt(p + int2(RELIEF_STEP, 0));
                float t = DepthAt(p + int2(0, -RELIEF_STEP)), b = DepthAt(p + int2(0, RELIEF_STEP));
                if (max(max(l, r), max(t, b)) >= 0.99999)
                    return 1;
                float2 texelWorld = ReliefFrame.yz / mapSize;
                float dhdx = -(r - l) * ReliefFrame.x / (2 * RELIEF_STEP * texelWorld.x);
                float dhdy = -(b - t) * ReliefFrame.x / (2 * RELIEF_STEP * texelWorld.y);
                float3 normal = normalize(float3(-dhdx, -dhdy, 1));
                float lit = saturate(dot(normal, RELIEF_LIGHT)) / RELIEF_LIGHT.z;
                int2 last = int2(mapSize) - 1;
                float h0 = HeightAt(p, last);
                if (ReliefOptions.x > 0.5) {
                    lit *= 1 - SHADOW_DARKNESS * CastShadow(p, last, texelWorld, h0);
                    lit *= 1 - CONTACT_DARKNESS * ContactShade(p, last, texelWorld, h0);
                }
                return clamp(lerp(1, lit, RELIEF_STRENGTH), 0.5, 1.25);
            }

            float LumaAt(float2 uv, int dx, int dy)
            {
                return dot(ImageTex.Sample(ImageSampler, uv + float2(dx, dy) * TexelSize.xy).xyz, luma);
            }

            PS_OUTPUT main(PS_INPUT input)
            {
                PS_OUTPUT output;
                const float2 uv = input.TexCoord;

                float tl = LumaAt(uv, -1, -1), t = LumaAt(uv, 0, -1), tr = LumaAt(uv, 1, -1);
                float l  = LumaAt(uv, -1,  0),                         r  = LumaAt(uv, 1,  0);
                float bl = LumaAt(uv, -1,  1), b = LumaAt(uv, 0,  1), br = LumaAt(uv, 1,  1);
                float gx = (tr + 2 * r + br) - (tl + 2 * l + bl);
                float gy = (bl + 2 * b + br) - (tl + 2 * t + tr);
                float ramp = saturate((length(float2(gx, gy)) - EDGE_FLOOR) / (EDGE_FULL - EDGE_FLOOR));
                float edge = ramp * ramp;

                float4 colorCC = ImageTex.Sample(ImageSampler, uv);
                float luminance = dot(colorCC.xyz, luma);

                float2 border = min(uv, 1 - uv);
                float edgeFade = smoothstep(0, BORDER_FADE, border.x) * smoothstep(0, BORDER_FADE, border.y);

                float3 color = saturate(colorCC.xyz * BRIGHTNESS);
                float gray = dot(color, luma);
                color = saturate(lerp(gray.xxx, color, COLOR_AMOUNT));
                color = saturate(color * (1 + WARMTH * float3(0.12, 0, -0.24)));
                float tone = smoothstep(0.02, 0.8, dot(color, luma));
                color = lerp(color, lerp(float3(0.22, 0.16, 0.10), float3(0.92, 0.84, 0.66), tone), PAPER);
                color = saturate(color * Relief(uv));
                color *= 1 - OUTLINE * edge;

                output.Color.xyz = color;
                float solid = max(smoothstep(0, 0.06, luminance), edge);
                output.Color.w = solid * (1 - colorCC.w) * edgeFade;
                return output;
            })";

        using VariantKey = std::array<int, 6>;
        std::map<VariantKey, ComPtr<ID3D11PixelShader>> g_variants;
        ID3D11PixelShader*                               g_vanillaShader = nullptr;

        bool LookLog() { return Settings::GetSingleton()->debugLogging; }

        bool IsOurShader(const void* a_shader) {
            for (const auto& [key, variant] : g_variants)
                if (variant.Get() == a_shader)
                    return true;
            return false;
        }

        ID3D11PixelShader* ColorShader() {
            const auto* settings = Settings::GetSingleton();
            const auto steps = [](float a_value, float a_perUnit) { return static_cast<int>(std::lround(a_value * a_perUnit)); };
            const VariantKey key{ steps(settings->lookOutline, 100.0f),
                                  steps(settings->lookBrightness, 100.0f),
                                  steps(settings->lookColorAmount, 20.0f),
                                  steps(settings->lookWarmth, 20.0f),
                                  steps(settings->lookPaperTone, 20.0f),
                                  settings->lookRelief ? steps(settings->lookReliefStrength, 20.0f) : 0 };
            if (auto it = g_variants.find(key); it != g_variants.end())
                return it->second.Get();
            auto& slot = g_variants[key];

            auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
            auto* device = renderer ? reinterpret_cast<ID3D11Device*>(renderer->GetRuntimeData().forwarder) : nullptr;
            if (!device)
                return nullptr;

            const std::string outlineText = std::format("{:.2f}", key[0] / 100.0f);
            const std::string brightnessText = std::format("{:.2f}", key[1] / 100.0f);
            const std::string colorAmountText = std::format("{:.2f}", key[2] / 20.0f);
            const std::string warmthText = std::format("{:.2f}", key[3] / 20.0f);
            const std::string paperText = std::format("{:.2f}", key[4] / 20.0f);
            const std::string reliefText = std::format("{:.2f}", key[5] / 20.0f);
            const D3D_SHADER_MACRO macros[] = {
                { "OUTLINE", outlineText.c_str() },
                { "BRIGHTNESS", brightnessText.c_str() },
                { "COLOR_AMOUNT", colorAmountText.c_str() },
                { "WARMTH", warmthText.c_str() },
                { "PAPER", paperText.c_str() },
                { "RELIEF_STRENGTH", reliefText.c_str() },
                { nullptr, nullptr },
            };

            constexpr UINT compileFlags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_PACK_MATRIX_COLUMN_MAJOR;
            ComPtr<ID3DBlob> code, errors;
            HRESULT hr = D3DCompile(kColorShaderSource, sizeof(kColorShaderSource) - 1, "LME_ISLocalMapColor",
                macros, nullptr, "main", "ps_5_0", compileFlags, 0, code.GetAddressOf(), errors.GetAddressOf());
            if (SUCCEEDED(hr))
                hr = device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                    slot.ReleaseAndGetAddressOf());

            if (FAILED(hr)) {
                SKSE::log::warn("LocalMapLook: color shader unavailable hr={:#x} error={}",
                    static_cast<std::uint32_t>(hr), errors ? static_cast<const char*>(errors->GetBufferPointer()) : "none");
                slot.Reset();
                return nullptr;
            }
            SKSE::log::info("LocalMapLook: color shader compiled outline={} brightness={} color={} warmth={} paper={} relief={} variants={}",
                outlineText, brightnessText, colorAmountText, warmthText, paperText, reliefText, g_variants.size());
            return slot.Get();
        }

        RE::BSImagespaceShader* LocalMapShader() {
            auto* manager = RE::ImageSpaceManager::GetSingleton();
            if (!manager || manager->effects.size() <= kLocalMapEffectIndex)
                return nullptr;
            auto* shader = skyrim_cast<RE::BSImagespaceShader*>(manager->effects[kLocalMapEffectIndex]);
            if (!shader || !shader->fxpFilename || std::strcmp(shader->fxpFilename, "ISLocalMap") != 0)
                return nullptr;
            return shader;
        }
    }

    const char* DetectedColorModName() {
        static const char* name = []() -> const char* {
            const bool upgrade = GetModuleHandleW(L"LocalMapUpgrade.dll") != nullptr;
            const bool color = GetModuleHandleW(L"Luckycheech_LocalMap_Color.dll") != nullptr;
            if (upgrade && color) return "Local Map Upgrade & Local Map Color";
            if (upgrade) return "Local Map Upgrade";
            if (color) return "Local Map Color";
            return nullptr;
        }();
        return name;
    }

    bool OtherColorModLoaded() {
        return DetectedColorModName() != nullptr;
    }

    static void RememberVanilla(RE::BSGraphics::PixelShader* a_record) {
        auto* current = reinterpret_cast<ID3D11PixelShader*>(a_record->shader);
        if (current && !IsOurShader(current))
            g_vanillaShader = current;
    }

    void CompileColorShader() {
        const auto* settings = Settings::GetSingleton();
        if (OtherColorModLoaded() || !settings->lookColor)
            return;
        const auto started = std::chrono::steady_clock::now();
        ColorShader();
        SKSE::log::info("LocalMapLook: color shader ready at startup in {:.1f}ms",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
    }

    void SyncGameLocalMap() {
        if (OtherColorModLoaded())
            return;
        auto* shader = LocalMapShader();
        if (!shader)
            return;

        const bool wanted = Settings::GetSingleton()->lookColor;
        for (auto* record : shader->pixelShaders) {
            if (!record)
                continue;
            RememberVanilla(record);
            ID3D11PixelShader* target = wanted ? ColorShader() : nullptr;
            if (!target)
                target = g_vanillaShader;
            auto* current = reinterpret_cast<ID3D11PixelShader*>(record->shader);
            if (!target || current == target)
                continue;
            record->shader = reinterpret_cast<REX::W32::ID3D11PixelShader*>(target);
            SKSE::log::info("LocalMapLook: game local map shader set to {}", target == g_vanillaShader ? "game" : "color");
        }
    }

    namespace {
        constexpr UINT kDepthSlot = 4;
        constexpr UINT kReliefBufferSlot = 4;
        constexpr std::ptrdiff_t kCameraBeforeParam = 0x302D0 - 0x30260;

        struct ReliefConstants {
            float heightRange = 0.0f;
            float frameWidth = 0.0f;
            float frameHeight = 0.0f;
            float depthBound = 0.0f;
            float shadowsOn = 0.0f;
            float unused[3]{};
        };

        class GpuPassTimer {
        public:
            void Start(ID3D11Device* a_device, ID3D11DeviceContext* a_context, bool a_relief, bool a_shadows) {
                if (!_disjoint) {
                    D3D11_QUERY_DESC desc{ D3D11_QUERY_TIMESTAMP_DISJOINT, 0 };
                    a_device->CreateQuery(&desc, _disjoint.GetAddressOf());
                    desc.Query = D3D11_QUERY_TIMESTAMP;
                    a_device->CreateQuery(&desc, _start.GetAddressOf());
                    a_device->CreateQuery(&desc, _end.GetAddressOf());
                }
                if (!_disjoint || !_start || !_end)
                    return;
                if (_pending && !LogFinished(a_context))
                    return;
                a_context->Begin(_disjoint.Get());
                a_context->End(_start.Get());
                _running = true;
                _relief = a_relief;
                _shadows = a_shadows;
            }

            void Stop(ID3D11DeviceContext* a_context) {
                if (!_running)
                    return;
                _running = false;
                a_context->End(_end.Get());
                a_context->End(_disjoint.Get());
                _pending = true;
            }

        private:
            bool LogFinished(ID3D11DeviceContext* a_context) {
                constexpr UINT kNoFlush = D3D11_ASYNC_GETDATA_DONOTFLUSH;
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
                UINT64 start = 0, end = 0;
                if (a_context->GetData(_disjoint.Get(), &clock, sizeof(clock), kNoFlush) != S_OK ||
                    a_context->GetData(_start.Get(), &start, sizeof(start), kNoFlush) != S_OK ||
                    a_context->GetData(_end.Get(), &end, sizeof(end), kNoFlush) != S_OK)
                    return false;
                _pending = false;
                if (!clock.Disjoint && clock.Frequency != 0)
                    SKSE::log::info("LocalMapLook: ISLocalMap pass gpu={:.3f}ms relief={} shadows={}",
                        (end - start) * 1000.0 / clock.Frequency, _relief, _shadows);
                return true;
            }

            ComPtr<ID3D11Query> _disjoint, _start, _end;
            bool                _running = false;
            bool                _pending = false;
            bool                _relief = false;
            bool                _shadows = false;
        };
        GpuPassTimer g_passTimer;
        bool         g_radarSnapshot = false;

        template <class Pass>
        void RunTimedPass(RE::BSGraphics::Renderer* a_renderer, ID3D11DeviceContext* a_context, bool a_relief, Pass&& a_pass) {
            const bool timed = LookLog() && a_renderer && a_context;
            if (timed)
                g_passTimer.Start(reinterpret_cast<ID3D11Device*>(a_renderer->GetRuntimeData().forwarder), a_context,
                    a_relief, a_relief && !g_radarSnapshot);
            a_pass();
            if (timed)
                g_passTimer.Stop(a_context);
        }

        ComPtr<ID3D11Buffer> g_reliefBuffer;
        bool                 g_reliefSeen = false;

        ID3D11Buffer* ReliefBuffer(RE::BSGraphics::Renderer* a_renderer) {
            if (g_reliefBuffer)
                return g_reliefBuffer.Get();
            auto* device = reinterpret_cast<ID3D11Device*>(a_renderer->GetRuntimeData().forwarder);
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = sizeof(ReliefConstants);
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            if (!device || FAILED(device->CreateBuffer(&desc, nullptr, g_reliefBuffer.ReleaseAndGetAddressOf())))
                SKSE::log::warn("LocalMapLook: relief constant buffer unavailable");
            return g_reliefBuffer.Get();
        }

        ID3D11ShaderResourceView* SceneDepth(RE::BSGraphics::Renderer* a_renderer) {
            auto* srv = reinterpret_cast<ID3D11ShaderResourceView*>(
                a_renderer->GetDepthStencilData().depthStencils[RE::RENDER_TARGET_DEPTHSTENCIL::kMAIN].depthSRV);
            if (!srv)
                return nullptr;
            D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
            srv->GetDesc(&desc);
            return desc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D ? srv : nullptr;
        }

        bool ReadCameraFrame(void* a_param, ReliefConstants& a_out) {
            auto* camera = reinterpret_cast<RE::LocalMapCamera*>(static_cast<std::byte*>(a_param) - kCameraBeforeParam);
            if (!camera->camera)
                return false;
            const auto& frustum = camera->camera->GetRuntimeData2().viewFrustum;
            a_out.heightRange = frustum.fFar - frustum.fNear;
            a_out.frameWidth = std::fabs(frustum.fRight - frustum.fLeft);
            a_out.frameHeight = std::fabs(frustum.fTop - frustum.fBottom);
            a_out.depthBound = 1.0f;
            return frustum.bOrtho && a_out.heightRange > 0.0f;
        }

        void LogRelief(ID3D11ShaderResourceView* a_depth, const ReliefConstants& a_frame) {
            ComPtr<ID3D11Resource> resource;
            a_depth->GetResource(resource.GetAddressOf());
            ComPtr<ID3D11Texture2D> texture;
            D3D11_TEXTURE2D_DESC desc{};
            if (resource && SUCCEEDED(resource.As(&texture)))
                texture->GetDesc(&desc);
            SKSE::log::info("LocalMapLook: depth relief bound depth={}x{} format={} samples={} range={:.1f} frame={:.1f}x{:.1f}",
                desc.Width, desc.Height, static_cast<int>(desc.Format), desc.SampleDesc.Count,
                a_frame.heightRange, a_frame.frameWidth, a_frame.frameHeight);
        }

        void DetachDepthTarget(ID3D11DeviceContext* a_context) {
            std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> targets{};
            ID3D11DepthStencilView* depthTarget = nullptr;
            a_context->OMGetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), &depthTarget);
            if (depthTarget) {
                a_context->OMSetRenderTargets(static_cast<UINT>(targets.size()), targets.data(), nullptr);
                depthTarget->Release();
            }
            for (auto* target : targets)
                if (target)
                    target->Release();
        }

        struct RenderLocalMapEffect {
            static void thunk(void* a_manager, std::uint32_t a_effect, std::uint32_t a_source,
                std::uint32_t a_target, void* a_param) {
                auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
                auto* context = renderer ? reinterpret_cast<ID3D11DeviceContext*>(renderer->GetRuntimeData().context) : nullptr;
                const auto* settings = Settings::GetSingleton();
                const bool reliefOn = settings->lookColor && settings->lookRelief && settings->lookReliefStrength > 0.0f;
                auto* depth = (renderer && reliefOn) ? SceneDepth(renderer) : nullptr;
                ReliefConstants frame;
                auto* buffer = (context && depth && a_param && ReadCameraFrame(a_param, frame)) ? ReliefBuffer(renderer) : nullptr;
                if (!buffer) {
                    RunTimedPass(renderer, context, false, [&] { func(a_manager, a_effect, a_source, a_target, a_param); });
                    return;
                }
                frame.shadowsOn = g_radarSnapshot ? 0.0f : 1.0f;

                if (!g_reliefSeen || LookLog())
                    LogRelief(depth, frame);
                g_reliefSeen = true;

                DetachDepthTarget(context);

                ComPtr<ID3D11ShaderResourceView> savedDepthSlot;
                ComPtr<ID3D11Buffer>             savedBufferSlot;
                context->PSGetShaderResources(kDepthSlot, 1, savedDepthSlot.GetAddressOf());
                context->PSGetConstantBuffers(kReliefBufferSlot, 1, savedBufferSlot.GetAddressOf());

                context->UpdateSubresource(buffer, 0, nullptr, &frame, 0, 0);
                context->PSSetShaderResources(kDepthSlot, 1, &depth);
                context->PSSetConstantBuffers(kReliefBufferSlot, 1, &buffer);

                RunTimedPass(renderer, context, true, [&] { func(a_manager, a_effect, a_source, a_target, a_param); });

                ID3D11ShaderResourceView* oldDepth = savedDepthSlot.Get();
                ID3D11Buffer*             oldBuffer = savedBufferSlot.Get();
                context->PSSetShaderResources(kDepthSlot, 1, &oldDepth);
                context->PSSetConstantBuffers(kReliefBufferSlot, 1, &oldBuffer);
            }
            static inline REL::Relocation<void(void*, std::uint32_t, std::uint32_t, std::uint32_t, void*)> func;
        };
    }

    void SetRadarSnapshot(bool a_radar) {
        g_radarSnapshot = a_radar;
    }

    void InstallDepthRelief() {
        const std::uintptr_t callSite = REL::RelocationID(16094, 16335).address() + REL::Relocate(0x4FE, 0x501);
        constexpr std::uint8_t kCallOpcode = 0xE8;
        if (*reinterpret_cast<const std::uint8_t*>(callSite) != kCallOpcode) {
            SKSE::log::error("LocalMapLook: depth relief call site {:#x} is not a call, relief off", callSite);
            return;
        }
        RenderLocalMapEffect::func = SKSE::GetTrampoline().write_call<5>(callSite, RenderLocalMapEffect::thunk);
        SKSE::log::info("LocalMapLook: depth relief hook installed");
    }
}
