// STATUS: Edge smoothing for the open local map, see memory/project_map_smoothing.md.
#include "LocalMapSmoothing.h"
#include "Settings.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <polyhook2/Detour/x64Detour.hpp>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <cstring>
#include <memory>

namespace LocalMapSmoothing {
    using Microsoft::WRL::ComPtr;

    namespace {
        constexpr REL::RelocationID kRenderLocalMapID{ 16094, 16335 };
        constexpr std::size_t kCameraOffset = 0x30260;
        constexpr std::uint32_t kStillSamples = 32;
        constexpr std::uint32_t kMovingSamples = 6;
        constexpr auto kReopenGap = std::chrono::milliseconds(250);

        constexpr char kVertexSource[] = R"(
            float4 main(uint id : SV_VertexID) : SV_Position {
                float2 uv = float2((id << 1) & 2, id & 2);
                return float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
            })";
        constexpr char kCopySource[] = R"(
            Texture2D<float4> Source : register(t0);
            float4 main(float4 pos : SV_Position) : SV_Target {
                return Source.Load(int3(pos.xy, 0));
            })";
        constexpr char kBlendSource[] = R"(
            Texture2D<float4> Current : register(t0);
            Texture2D<float4> History : register(t1);
            SamplerState Linear : register(s0);
            cbuffer Blend : register(b0) {
                float4 Reproject;
                float4 Params;
            };
            float4 main(float4 pos : SV_Position) : SV_Target {
                float4 current = Current.Load(int3(pos.xy, 0));
                float2 previous = pos.xy * Params.zw * Reproject.xy + Reproject.zw;
                if (Params.y < 0.5 || any(previous < 0.0) || any(previous > 1.0))
                    return current;
                return lerp(History.SampleLevel(Linear, previous, 0), current, Params.x);
            })";

        struct BlendConstants {
            float reproject[4];
            float params[4];
        };

        using RenderLocalMap_t = void (*)(void*);
        std::unique_ptr<PLH::x64Detour> g_detour;
        std::uint64_t g_original = 0;

        ComPtr<ID3D11VertexShader> g_vertexShader;
        ComPtr<ID3D11PixelShader> g_copyShader;
        ComPtr<ID3D11PixelShader> g_blendShader;
        ComPtr<ID3D11SamplerState> g_linearClamp;
        ComPtr<ID3D11Buffer> g_constants;
        ComPtr<ID3D11RenderTargetView> g_historyTarget[2];
        ComPtr<ID3D11ShaderResourceView> g_historyView[2];
        int g_newest = 0;
        UINT g_width = 0;
        UINT g_height = 0;
        bool g_failed = false;

        std::uint32_t g_samples = 0;
        std::uint32_t g_jitterIndex = 0;
        RE::NiTransform g_lastWorld{};
        RE::NiFrustum g_lastFrustum{};
        std::array<float, 8> g_lastLook{};
        std::chrono::steady_clock::time_point g_lastFrame{};

        void DrawOriginal(void* a_renderer) {
            reinterpret_cast<RenderLocalMap_t>(g_original)(a_renderer);
        }

        bool MapMenuOpen() {
            auto* ui = RE::UI::GetSingleton();
            return ui && ui->IsMenuOpen(RE::MapMenu::MENU_NAME);
        }

        std::array<float, 8> LookSettings() {
            const auto* s = Settings::GetSingleton();
            return { s->lookColor ? 1.0f : 0.0f, s->lookColorAmount, s->lookWarmth, s->lookPaperTone, s->lookOutline,
                s->lookBrightness, s->lookRelief ? 1.0f : 0.0f, s->lookReliefStrength };
        }

        float Halton(std::uint32_t a_index, std::uint32_t a_base) {
            float result = 0.0f;
            float fraction = 1.0f / static_cast<float>(a_base);
            for (std::uint32_t i = a_index; i > 0; i /= a_base) {
                result += fraction * static_cast<float>(i % a_base);
                fraction /= static_cast<float>(a_base);
            }
            return result;
        }

        template <class Shader>
        bool Compile(ID3D11Device* a_device, const char* a_source, std::size_t a_size, const char* a_profile, ComPtr<Shader>& a_out) {
            ComPtr<ID3DBlob> code, errors;
            HRESULT hr = D3DCompile(a_source, a_size, "LME_MapSmoothing", nullptr, nullptr, "main", a_profile, 0, 0,
                code.GetAddressOf(), errors.GetAddressOf());
            if (SUCCEEDED(hr)) {
                if constexpr (std::is_same_v<Shader, ID3D11VertexShader>) {
                    hr = a_device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, a_out.GetAddressOf());
                } else {
                    hr = a_device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, a_out.GetAddressOf());
                }
            }
            if (FAILED(hr)) {
                logger::error("MapSmoothing: {} shader failed {}", a_profile,
                    errors ? static_cast<const char*>(errors->GetBufferPointer()) : "none");
                return false;
            }
            return true;
        }

        bool CreateShaders(ID3D11Device* a_device) {
            if (g_blendShader) {
                return true;
            }
            D3D11_SAMPLER_DESC sampler{};
            sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            sampler.MaxLOD = D3D11_FLOAT32_MAX;
            D3D11_BUFFER_DESC buffer{};
            buffer.ByteWidth = sizeof(BlendConstants);
            buffer.Usage = D3D11_USAGE_DEFAULT;
            buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
            const bool created = Compile(a_device, kVertexSource, sizeof(kVertexSource) - 1, "vs_5_0", g_vertexShader) &&
                                 Compile(a_device, kCopySource, sizeof(kCopySource) - 1, "ps_5_0", g_copyShader) &&
                                 SUCCEEDED(a_device->CreateSamplerState(&sampler, g_linearClamp.GetAddressOf())) &&
                                 SUCCEEDED(a_device->CreateBuffer(&buffer, nullptr, g_constants.GetAddressOf())) &&
                                 Compile(a_device, kBlendSource, sizeof(kBlendSource) - 1, "ps_5_0", g_blendShader);
            return created;
        }

        bool CreateHistory(ID3D11Device* a_device, ID3D11Texture2D* a_mapTexture) {
            D3D11_TEXTURE2D_DESC mapDesc{};
            a_mapTexture->GetDesc(&mapDesc);
            if (g_historyView[0] && g_width == mapDesc.Width && g_height == mapDesc.Height) {
                return true;
            }
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = mapDesc.Width;
            desc.Height = mapDesc.Height;
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            for (int i = 0; i < 2; ++i) {
                ComPtr<ID3D11Texture2D> texture;
                g_historyTarget[i].Reset();
                g_historyView[i].Reset();
                if (FAILED(a_device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf())) ||
                    FAILED(a_device->CreateRenderTargetView(texture.Get(), nullptr, g_historyTarget[i].GetAddressOf())) ||
                    FAILED(a_device->CreateShaderResourceView(texture.Get(), nullptr, g_historyView[i].GetAddressOf()))) {
                    logger::error("MapSmoothing: history {}x{} failed", desc.Width, desc.Height);
                    g_historyView[0].Reset();
                    return false;
                }
            }
            g_width = desc.Width;
            g_height = desc.Height;
            g_samples = 0;
            logger::info("MapSmoothing: history {}x{}", desc.Width, desc.Height);
            return true;
        }

        // The engine caches its D3D state, so everything changed here goes back as it was.
        struct SavedState {
            ComPtr<ID3D11RenderTargetView> targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
            ComPtr<ID3D11DepthStencilView> depthTarget;
            ComPtr<ID3D11BlendState> blend;
            float blendFactor[4]{};
            UINT sampleMask = 0;
            ComPtr<ID3D11DepthStencilState> depthState;
            UINT stencilRef = 0;
            ComPtr<ID3D11RasterizerState> rasterizer;
            D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
            UINT viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
            ComPtr<ID3D11InputLayout> layout;
            D3D11_PRIMITIVE_TOPOLOGY topology{};
            ComPtr<ID3D11VertexShader> vertexShader;
            ComPtr<ID3D11GeometryShader> geometryShader;
            ComPtr<ID3D11PixelShader> pixelShader;
            ComPtr<ID3D11ShaderResourceView> views[2];
            ComPtr<ID3D11SamplerState> sampler;
            ComPtr<ID3D11Buffer> constants;

            void Save(ID3D11DeviceContext* a_context) {
                ID3D11RenderTargetView* rawTargets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
                a_context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rawTargets, depthTarget.GetAddressOf());
                for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) {
                    targets[i].Attach(rawTargets[i]);
                }
                a_context->OMGetBlendState(blend.GetAddressOf(), blendFactor, &sampleMask);
                a_context->OMGetDepthStencilState(depthState.GetAddressOf(), &stencilRef);
                a_context->RSGetState(rasterizer.GetAddressOf());
                a_context->RSGetViewports(&viewportCount, viewports);
                a_context->IAGetInputLayout(layout.GetAddressOf());
                a_context->IAGetPrimitiveTopology(&topology);
                a_context->VSGetShader(vertexShader.GetAddressOf(), nullptr, nullptr);
                a_context->GSGetShader(geometryShader.GetAddressOf(), nullptr, nullptr);
                a_context->PSGetShader(pixelShader.GetAddressOf(), nullptr, nullptr);
                ID3D11ShaderResourceView* rawViews[2]{};
                a_context->PSGetShaderResources(0, 2, rawViews);
                views[0].Attach(rawViews[0]);
                views[1].Attach(rawViews[1]);
                a_context->PSGetSamplers(0, 1, sampler.GetAddressOf());
                a_context->PSGetConstantBuffers(0, 1, constants.GetAddressOf());
            }

            void Restore(ID3D11DeviceContext* a_context) {
                ID3D11ShaderResourceView* noViews[2]{};
                a_context->PSSetShaderResources(0, 2, noViews);
                ID3D11RenderTargetView* rawTargets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
                for (UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i) {
                    rawTargets[i] = targets[i].Get();
                }
                a_context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rawTargets, depthTarget.Get());
                a_context->OMSetBlendState(blend.Get(), blendFactor, sampleMask);
                a_context->OMSetDepthStencilState(depthState.Get(), stencilRef);
                a_context->RSSetState(rasterizer.Get());
                a_context->RSSetViewports(viewportCount, viewports);
                a_context->IASetInputLayout(layout.Get());
                a_context->IASetPrimitiveTopology(topology);
                a_context->VSSetShader(vertexShader.Get(), nullptr, 0);
                a_context->GSSetShader(geometryShader.Get(), nullptr, 0);
                a_context->PSSetShader(pixelShader.Get(), nullptr, 0);
                ID3D11ShaderResourceView* rawViews[2] = { views[0].Get(), views[1].Get() };
                a_context->PSSetShaderResources(0, 2, rawViews);
                ID3D11SamplerState* rawSampler = sampler.Get();
                a_context->PSSetSamplers(0, 1, &rawSampler);
                ID3D11Buffer* rawConstants = constants.Get();
                a_context->PSSetConstantBuffers(0, 1, &rawConstants);
            }
        };

        void DrawFullScreen(ID3D11DeviceContext* a_context, ID3D11PixelShader* a_shader, ID3D11RenderTargetView* a_target,
            ID3D11ShaderResourceView* a_first, ID3D11ShaderResourceView* a_second) {
            ID3D11ShaderResourceView* noViews[2]{};
            a_context->PSSetShaderResources(0, 2, noViews);
            a_context->OMSetRenderTargets(1, &a_target, nullptr);
            ID3D11ShaderResourceView* views[2] = { a_first, a_second };
            a_context->PSSetShaderResources(0, 2, views);
            a_context->PSSetShader(a_shader, nullptr, 0);
            a_context->Draw(3, 0);
        }

        void BlendIntoMap(ID3D11DeviceContext* a_context, const RE::BSGraphics::RenderTargetData& a_map, const BlendConstants& a_constants) {
            SavedState saved;
            saved.Save(a_context);

            const D3D11_VIEWPORT viewport{ 0.0f, 0.0f, static_cast<float>(g_width), static_cast<float>(g_height), 0.0f, 1.0f };
            a_context->RSSetViewports(1, &viewport);
            a_context->RSSetState(nullptr);
            a_context->OMSetDepthStencilState(nullptr, 0);
            a_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
            a_context->IASetInputLayout(nullptr);
            a_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            a_context->VSSetShader(g_vertexShader.Get(), nullptr, 0);
            a_context->GSSetShader(nullptr, nullptr, 0);
            a_context->UpdateSubresource(g_constants.Get(), 0, nullptr, &a_constants, 0, 0);
            ID3D11Buffer* constants = g_constants.Get();
            a_context->PSSetConstantBuffers(0, 1, &constants);
            ID3D11SamplerState* sampler = g_linearClamp.Get();
            a_context->PSSetSamplers(0, 1, &sampler);

            const int previous = g_newest;
            g_newest = 1 - g_newest;
            DrawFullScreen(a_context, g_blendShader.Get(), g_historyTarget[g_newest].Get(),
                reinterpret_cast<ID3D11ShaderResourceView*>(a_map.SRV), g_historyView[previous].Get());
            DrawFullScreen(a_context, g_copyShader.Get(), reinterpret_cast<ID3D11RenderTargetView*>(a_map.RTV),
                g_historyView[g_newest].Get(), nullptr);

            saved.Restore(a_context);
        }

        // NiCamera axes, column 1 is up and column 2 is right.
        void FollowCamera(const RE::NiTransform& a_world, const RE::NiFrustum& a_frustum, float (&a_out)[4]) {
            const RE::NiPoint3 move = a_world.translate - g_lastWorld.translate;
            const auto& axes = g_lastWorld.rotate.entry;
            const float moveUp = move.x * axes[0][1] + move.y * axes[1][1] + move.z * axes[2][1];
            const float moveRight = move.x * axes[0][2] + move.y * axes[1][2] + move.z * axes[2][2];
            const float lastWidth = g_lastFrustum.fRight - g_lastFrustum.fLeft;
            const float lastHeight = g_lastFrustum.fTop - g_lastFrustum.fBottom;
            a_out[0] = (a_frustum.fRight - a_frustum.fLeft) / lastWidth;
            a_out[1] = (a_frustum.fTop - a_frustum.fBottom) / lastHeight;
            a_out[2] = (a_frustum.fLeft + moveRight - g_lastFrustum.fLeft) / lastWidth;
            a_out[3] = (g_lastFrustum.fTop - a_frustum.fTop - moveUp) / lastHeight;
        }

        void ShiftBySubPixel(RE::NiFrustum& a_frustum) {
            g_jitterIndex = g_jitterIndex % kStillSamples + 1;
            const float shiftX = (Halton(g_jitterIndex, 2) - 0.5f) * (a_frustum.fRight - a_frustum.fLeft) / static_cast<float>(g_width);
            const float shiftY = (Halton(g_jitterIndex, 3) - 0.5f) * (a_frustum.fTop - a_frustum.fBottom) / static_cast<float>(g_height);
            a_frustum.fLeft += shiftX;
            a_frustum.fRight += shiftX;
            a_frustum.fTop += shiftY;
            a_frustum.fBottom += shiftY;
        }

        void RenderLocalMap(void* a_renderer) {
            auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
            auto* mapCamera = reinterpret_cast<RE::LocalMapCamera*>(static_cast<std::byte*>(a_renderer) + kCameraOffset);
            RE::NiCamera* camera = mapCamera->camera.get();
            if (g_failed || !renderer || !camera || !Settings::GetSingleton()->localMapSmoothing || !MapMenuOpen() ||
                !camera->GetRuntimeData2().viewFrustum.bOrtho) {
                DrawOriginal(a_renderer);
                return;
            }

            auto& runtime = renderer->GetRuntimeData();
            auto& map = runtime.renderTargets[RE::RENDER_TARGETS::kLOCAL_MAP];
            auto* device = reinterpret_cast<ID3D11Device*>(runtime.forwarder);
            auto* context = reinterpret_cast<ID3D11DeviceContext*>(runtime.context);
            if (!device || !context || !map.texture || !map.RTV || !map.SRV) {
                DrawOriginal(a_renderer);
                return;
            }
            if (!CreateShaders(device) || !CreateHistory(device, reinterpret_cast<ID3D11Texture2D*>(map.texture))) {
                g_failed = true;
                logger::error("MapSmoothing: setup failed, smoothing off");
                DrawOriginal(a_renderer);
                return;
            }

            auto& frustum = camera->GetRuntimeData2().viewFrustum;
            const auto now = std::chrono::steady_clock::now();
            const auto look = LookSettings();
            const bool restart = now - g_lastFrame > kReopenGap || look != g_lastLook ||
                                 std::memcmp(&camera->world.rotate, &g_lastWorld.rotate, sizeof(RE::NiMatrix3)) != 0;
            const bool moved = std::memcmp(&camera->world.translate, &g_lastWorld.translate, sizeof(RE::NiPoint3)) != 0 ||
                               std::memcmp(&frustum, &g_lastFrustum, sizeof(RE::NiFrustum)) != 0;

            BlendConstants constants{ { 1.0f, 1.0f, 0.0f, 0.0f },
                { 1.0f, restart ? 0.0f : 1.0f, 1.0f / static_cast<float>(g_width), 1.0f / static_cast<float>(g_height) } };
            if (restart) {
                g_samples = 0;
            } else if (moved) {
                FollowCamera(camera->world, frustum, constants.reproject);
                g_samples = (std::min)(g_samples, kMovingSamples - 1);
            }
            g_lastWorld = camera->world;
            g_lastFrustum = frustum;
            g_lastLook = look;
            g_lastFrame = now;

            const bool settled = g_samples >= kStillSamples && !restart && !moved;
            if (!settled) {
                const RE::NiFrustum unshifted = frustum;
                if (g_samples > 0) {
                    ShiftBySubPixel(frustum);
                }
                DrawOriginal(a_renderer);
                frustum = unshifted;
                ++g_samples;
            }
            constants.params[0] = settled ? 0.0f : 1.0f / static_cast<float>(g_samples);
            BlendIntoMap(context, map, constants);
        }
    }

    void Install() {
        const std::uintptr_t target = kRenderLocalMapID.address();
        g_detour = std::make_unique<PLH::x64Detour>(target, reinterpret_cast<std::uint64_t>(&RenderLocalMap), &g_original);
        if (!g_detour->hook()) {
            logger::error("MapSmoothing: hook on {:#x} failed", target);
            g_detour.reset();
            g_original = 0;
            return;
        }
        logger::info("MapSmoothing: installed");
    }
}
