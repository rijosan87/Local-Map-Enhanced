#pragma once

namespace LocalMapLookShader {
    bool OtherColorModLoaded();
    const char* DetectedColorModName();
    void InstallDepthRelief();
    void SetRadarSnapshot(bool a_radar);
    void CompileColorShader();
    void SyncGameLocalMap();
}
