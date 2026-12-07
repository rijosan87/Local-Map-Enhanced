#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

class Settings {
public:
    static Settings* GetSingleton();

    void Load();
    void Save();
    void ApplyLookFilter(std::int32_t a_filter);

    bool         debugLogging = false;
    std::string  language = "LocalMapEnhanced_en";
    bool         localMapFullScreen = true;
    bool         lookHDImage = true;
    bool         localMapSmoothing = true;
    float        edgePanSpeed = 1.0f;
    float        keyPanSpeed = 1.0f;
    bool         lookColor = true;
    std::int32_t lookFilter = 0;  // 0 Color, 1 Natural, 2 Parchment
    float        lookColorAmount = 1.0f;
    float        lookWarmth = 0.0f;
    float        lookPaperTone = 0.0f;
    float        lookOutline = 0.25f;
    float        lookBrightness = 1.15f;
    bool         lookRelief = true;
    float        lookReliefStrength = 0.35f;

private:
    Settings() = default;
    static std::filesystem::path GetIniPath();
};
