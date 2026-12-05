#pragma once

// OGE engine self-tests and demo generators (run through OGE_Tests.exe).
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include <string>

namespace oge { struct Scene; }

namespace oge_editor {

int RunDemoGenerator(const std::string& outputPath);
int RunHeadlessPhysicsVerification(const std::string& filePath);
int RunBlendImportVerification(const std::string& blendPath);
int RunLightBakeAndMaterialSelfTest();
int RunExrVerification(const std::string& exrPath);
int RunExportVerification(const std::string& outputExePath);
int RunPegoAndAudioSelfTest();
int RunCharacterDemoGenerator(const std::string& outputPath);
int RunBogeDestructionDemoGenerator(const std::string& outputPath);
int RunCharacterAlsSelfTest();
int RunBogeCalibrationBenchmark();
int RunOgreDemosSelfTest();
int RunTriggerSystemSelfTest();
int RunCharacterControlsSelfTest();
int RunEnvironmentSelfTest();
int RunAudioSelfTest();
int RunZegoSelfTest(const std::string& savePath = std::string());
int RunZegoLiveSelfTest(const std::string& savePath = std::string());
int RunCinematicsSelfTest(const std::string& projectPath = std::string());
int RunTerrainSelfTest();
int RunStyleHash();
void UseTestBases(oge::Scene& scene);
int RunBasesSelfTest();
int RunExtrasBaseSelfTest();
int RunMakeExtrasBase(const std::string& out);
int RunExtrasBaseDemoGenerator(const std::string& path);
int GenerateBasesDemo(const std::string& path);
int RunMakeBase(const std::string& spec);
int RunReadBase(const std::string& spec);
int RunCitySelfTest();
int RunExtrasSelfTest();
int RunSelectionSelfTest();
int RunSelectionDemoGenerator(const std::string& path);
int RunNogeSelfTest();
int RunNogeDemoGenerator(const std::string& path);
int RunSceneShots(const std::string& listPath);
int RunExtrasShots(const std::string& listPath);
int RunExtrasPanelShot(const std::string& listPath);
int RunExtrasDemoGenerator(const std::string& path);
int GenerateCityDemo(const std::string& path);
int RunCityFilm(const std::string& spec);
int RunCityShots(const std::string& listPath);
int GenerateTerrainDemo(const std::string& path);
int ListTerrainPlaces(int seed);
int RunTerrainShots(const std::string& listPath);
int RunTerrainFilm(const std::string& spec);
int RunAddonsSelfTest(const std::string& savePath = std::string());
} // namespace oge_editor

namespace oge { struct Scene; }

namespace oge { struct Scene; }

namespace oge_editor {
// Bakes every ZEGO cloth of a scene with the ZOZO solver (blocking). False + message if it cannot.
bool BakeZegoSceneBlocking(oge::Scene& scene, std::string& outMessage);
int RunPegoDemoFilesGenerator(const std::string& outputFolder);
int RunOgreDemoFilesGenerator(const std::string& outputFolder);

} // namespace oge_editor
