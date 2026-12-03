#pragma once

namespace LocalMapLookShader {
    bool OtherColorModLoaded();
    const char* DetectedColorModName();
    void InstallDepthRelief();
    void CompileColorShader();
    void SyncGameLocalMap();
}
