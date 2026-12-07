#include "Settings.h"

#include <SimpleIni.h>
#include <algorithm>

Settings* Settings::GetSingleton() {
    static Settings instance;
    return &instance;
}

std::filesystem::path Settings::GetIniPath() {
    return std::filesystem::path("Data/SKSE/Plugins/LocalMapEnhanced.ini");
}

void Settings::Load() {
    const auto path = GetIniPath();
    CSimpleIniA ini;
    ini.SetUnicode();
    if (!std::filesystem::exists(path)) {
        logger::info("LocalMapEnhanced.ini not found, writing defaults");
        Save();
        return;
    }
    if (ini.LoadFile(path.c_str()) < 0) {
        logger::warn("Failed to load {}, using defaults", path.string());
        return;
    }

    debugLogging = ini.GetLongValue("General", "DebugLogging", debugLogging ? 1L : 0L) != 0;
    language = ini.GetValue("Localization", "Language", language.c_str());

    localMapFullScreen = ini.GetLongValue("LocalMap", "FullScreen", localMapFullScreen ? 1L : 0L) != 0;
    lookHDImage = ini.GetLongValue("LocalMap", "HDImage", lookHDImage ? 1L : 0L) != 0;
    localMapSmoothing = ini.GetLongValue("LocalMap", "Smoothing", localMapSmoothing ? 1L : 0L) != 0;
    edgePanSpeed = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "EdgePanSpeed", edgePanSpeed)), 0.1f, 2.0f);
    keyPanSpeed = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "KeyPanSpeed", keyPanSpeed)), 0.1f, 2.0f);
    lookColor = ini.GetLongValue("LocalMap", "ColorShader", lookColor ? 1L : 0L) != 0;
    lookFilter = std::clamp(static_cast<std::int32_t>(ini.GetLongValue("LocalMap", "Filter", lookFilter)), 0, 2);

    const bool hasTone = ini.GetValue("LocalMap", "ColorAmount") != nullptr ||
                         ini.GetValue("LocalMap", "Warmth") != nullptr ||
                         ini.GetValue("LocalMap", "PaperTone") != nullptr;
    if (hasTone) {
        lookColorAmount = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "ColorAmount", lookColorAmount)), 0.0f, 2.0f);
        lookWarmth = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "Warmth", lookWarmth)), -1.0f, 1.0f);
        lookPaperTone = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "PaperTone", lookPaperTone)), 0.0f, 1.0f);
    } else {
        ApplyLookFilter(lookFilter);
    }

    lookOutline = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "Outline", lookOutline)), 0.0f, 1.0f);
    lookBrightness = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "Brightness", lookBrightness)), 0.5f, 2.0f);
    lookRelief = ini.GetLongValue("LocalMap", "Relief", lookRelief ? 1L : 0L) != 0;
    lookReliefStrength = std::clamp(static_cast<float>(ini.GetDoubleValue("LocalMap", "ReliefStrength", lookReliefStrength)), 0.0f, 1.0f);
}

void Settings::Save() {
    const auto path = GetIniPath();
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);

    CSimpleIniA ini;
    ini.SetUnicode();
    if (std::filesystem::exists(path)) {
        ini.LoadFile(path.c_str());
    }

    ini.SetLongValue("General", "DebugLogging", debugLogging ? 1L : 0L);
    ini.SetValue("Localization", "Language", language.c_str());

    ini.SetLongValue("LocalMap", "FullScreen", localMapFullScreen ? 1L : 0L);
    ini.SetLongValue("LocalMap", "HDImage", lookHDImage ? 1L : 0L);
    ini.SetLongValue("LocalMap", "Smoothing", localMapSmoothing ? 1L : 0L);
    ini.SetDoubleValue("LocalMap", "EdgePanSpeed", edgePanSpeed);
    ini.SetDoubleValue("LocalMap", "KeyPanSpeed", keyPanSpeed);
    ini.SetLongValue("LocalMap", "ColorShader", lookColor ? 1L : 0L);
    ini.SetLongValue("LocalMap", "Filter", lookFilter);
    ini.SetDoubleValue("LocalMap", "ColorAmount", lookColorAmount);
    ini.SetDoubleValue("LocalMap", "Warmth", lookWarmth);
    ini.SetDoubleValue("LocalMap", "PaperTone", lookPaperTone);
    ini.SetDoubleValue("LocalMap", "Outline", lookOutline);
    ini.SetDoubleValue("LocalMap", "Brightness", lookBrightness);
    ini.SetLongValue("LocalMap", "Relief", lookRelief ? 1L : 0L);
    ini.SetDoubleValue("LocalMap", "ReliefStrength", lookReliefStrength);

    if (const SI_Error rc = ini.SaveFile(path.c_str()); rc < SI_OK) {
        logger::error("Failed to save {}: SimpleIni error {}", path.string(), rc);
    }
}

void Settings::ApplyLookFilter(std::int32_t a_filter) {
    struct Tone { float colorAmount, warmth, paperTone; };
    constexpr Tone kTones[] = { { 1.0f, 0.0f, 0.0f }, { 0.6f, 0.5f, 0.0f }, { 1.0f, 0.0f, 1.0f } };
    lookFilter = std::clamp(a_filter, 0, 2);
    const Tone& tone = kTones[lookFilter];
    lookColorAmount = tone.colorAmount;
    lookWarmth = tone.warmth;
    lookPaperTone = tone.paperTone;
}
