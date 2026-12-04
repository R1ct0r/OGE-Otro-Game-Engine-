#pragma once

// OGE engine self-tests and demo generators (run through OGE_Tests.exe).
// Moved verbatim from src/main.cpp during the Step 3 reorganisation (no behaviour change).

#include <string>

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
int RunPegoDemoFilesGenerator(const std::string& outputFolder);
int RunOgreDemoFilesGenerator(const std::string& outputFolder);

} // namespace oge_editor
