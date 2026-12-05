// OGE_Tests.exe: engine self-tests and demo generators, kept out of the editor executable.
//
//   OGE_Tests.exe --all                 Runs the whole suite (each test in its own process)
//                                       and prints a PASS / FAIL summary.
//   OGE_Tests.exe --verify-ogre         Single test (same flags the editor used to accept).
//   OGE_Tests.exe --help                Lists every command.

#include "core/paths.hpp"
#include "tests/self_tests.hpp"
#include "tests/test_report.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace oge_editor;

namespace {

void PrintHelp() {
    std::cout <<
        "OGE_Tests - autopruebas del motor OGE\n\n"
        "  --all                              Ejecuta toda la bateria y muestra un resumen\n"
        "  --verify-ogre                      Materiales OGRE, horneado de luces, video, multi-slot\n"
        "  --verify-ogre-demos                Demos OGRE: guardado/carga + render con sombras (OpenGL)\n"
        "  --verify-extras                    Extras Animados: armas, pisadas, guardado y fisicas\n"
        "  --verify-selection                 Mover varios objetos y mallas de Blender (sincronizacion)\n"
        "  --verify-noge                      NOGE, el tercer motor de render (imagenes y guardado)\n"
        "  --generate-noge-demo <out.oge>     Demo de NOGE (Luces y Sombras con el aspecto de bosque)\n"
        "  --verify-city                      Ciudad procedural: manzanas, trafico, semaforos y personaje\n"
        "  --verify-terrain                   Terreno procedural: mundo, caminos, nado y todas las fisicas juntas\n"
        "  --verify-triggers                  Trigger boxes: impulso inclinado, gravedad cero, personaje, demos PEGO\n"
        "  --generate-pego-demos <carpeta>    Genera los archivos .oge de las demos PEGO\n"
        "  --verify-character-controls        Personaje PEGO: salto desde reposo y tras caer, pasos\n"
        "  --verify-environment               Entorno: pasto que se aparta, pasto bajo objetos movidos, lluvia\n"
        "  --verify-audio                     Sonido: mezcla limpia, sin chasquidos, muros amortiguan, triggers\n"
        "  --verify-zego                      ZEGO: telas con ZOZO (horneado real en GPU si esta zego_solver)\n"
        "  --verify-zego-vivo                 ZEGO Vivo: telas en el juego (personaje <-> tela en tiempo real)\n"
        "  --verify-addons [demo.oge]         Addons: instalar .zip + libreria PolyHaven (texturas al nodo Base, HDRIs)\n"
        "  --verify-cinematics [demo.oge]     Cinematicas: caminos, transiciones, box, guardado + UV tras editar el .blend\n"
        "  --verify-pego-audio                Fisicas PEGO + audio\n"
        "  --verify-character                 Personaje ALS, NPC, BOGE, FEGO, entorno (usa Blender)\n"
        "  --verify-boge-calibration          Banco de 13 escenarios BOGE normal vs precalculado\n"
        "  --verify-demo <archivo.oge>        Simulacion sin ventana de una escena\n"
        "  --verify-blend <archivo.blend>     Importacion .blend + sincronizacion (usa Blender)\n"
        "  --verify-exr <archivo.exr>         Carga EXR + compresion PS2\n"
        "  --verify-export <salida.exe>       Exporta un juego standalone\n"
        "  --generate-demo <salida.oge>       Genera la demo de fisicas\n"
        "  --generate-character-demo <.oge>   Genera la demo de personaje\n"
        "  --generate-boge-demo <.oge>        Genera la demo de destruccion\n"
        "  --generate-ogre-demos <carpeta>    Genera los 5 proyectos de demo OGRE (.oge)\n";
}

#ifdef _WIN32
std::wstring QuoteArg(const std::wstring& a) {
    return L"\"" + a + L"\"";
}

// Runs this executable again with the given arguments and returns its exit code.
// Each test gets a fresh process, exactly as when they were run one by one.
int RunChild(const std::vector<std::string>& args) {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring cmd = QuoteArg(exe);
    for (const auto& a : args) {
        const std::filesystem::path asPath(std::u8string(a.begin(), a.end()));
        cmd += L" " + QuoteArg(asPath.wstring());
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(L'\0');
    if (!CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        std::cerr << "[OGE_Tests] No se pudo lanzar el subproceso de prueba.\n";
        return -1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}
#endif

int RunAll() {
#ifdef _WIN32
    // Each entry runs one or more steps (child processes) in order; it fails at the first failing step.
    struct Entry {
        std::string label;
        std::vector<std::vector<std::string>> steps;
    };
    const auto tempDir = std::filesystem::temp_directory_path();
    const std::string tempExport = oge::PathToUtf8(tempDir / "oge_tests_export_check.exe");
    // Physics / destruction scenes are generated fresh from code (no dependency on demo files)
    const std::string tempPhysics = oge::PathToUtf8(tempDir / "oge_tests_demo_fisicas.oge");
    const std::string tempBoge = oge::PathToUtf8(tempDir / "oge_tests_demo_boge.oge");
    const std::vector<Entry> suite = {
        {"OGRE (materiales, horneado, video)", {{"--verify-ogre"}}},
        {"Demos OGRE (guardado + render con sombras)", {{"--verify-ogre-demos"}}},
        {"Trigger boxes + demos PEGO", {{"--verify-triggers"}}},
        {"Controles del personaje (salto, suelo, escalones)", {{"--verify-character-controls"}}},
        {"Entorno (pasto interactivo, lluvia)", {{"--verify-environment"}}},
        {"Sonido (mezcla, muros, triggers)", {{"--verify-audio"}}},
        {"ZEGO telas (ZOZO contact solver)", {{"--verify-zego"}}},
        {"ZEGO Vivo (telas en el juego)", {{"--verify-zego-vivo"}}},
        {"Addons (instalacion .zip + PolyHaven)", {{"--verify-addons"}}},
        {"Cinematicas + UV tras editar el .blend", {{"--verify-cinematics"}}},
        {"Terreno procedural (mundo, nado, fisicas juntas)", {{"--verify-terrain"}}},
        {"Ciudad procedural (manzanas, trafico, fisicas)", {{"--verify-city"}}},
        {"Extras Animados (armas, pisadas, fisicas)", {{"--verify-extras"}}},
        {"Seleccion multiple y mallas de Blender", {{"--verify-selection"}}},
        {"Bases de Blender (crear, editar, leer, guardar)", {{"--verify-bases"}}},
        {"Base de Blender de los Extras Animados", {{"--verify-extras-base"}}},
        {"NOGE (tercer motor de render)", {{"--verify-noge"}}},
        {"PEGO + Audio", {{"--verify-pego-audio"}}},
        {"Escena de fisicas (generada)", {{"--generate-demo", tempPhysics}, {"--verify-demo", tempPhysics}}},
        {"Escena de destruccion BOGE (generada)", {{"--generate-boge-demo", tempBoge}, {"--verify-demo", tempBoge}}},
        {"Importacion .blend con UV (demo_blender_uv.blend)", {{"--verify-blend", oge::ProjectPathUtf8("demo_scenes/demo_blender_uv.blend")}}},
        {"EXR (kloppenheim_02_puresky_1k.exr)", {{"--verify-exr", oge::ProjectPathUtf8("demo_hdri/kloppenheim_02_puresky_1k.exr")}}},
        {"Exportar juego .exe", {{"--verify-export", tempExport}}},
        {"Personaje / NPC / BOGE / FEGO / Entorno", {{"--verify-character"}}},
        {"Calibracion BOGE (13 escenarios)", {{"--verify-boge-calibration"}}},
    };

    struct Result {
        std::string label;
        int code;
        double seconds;
    };
    std::vector<Result> results;
    for (const auto& e : suite) {
        std::cout << "\n==================== " << e.label << " ====================\n" << std::flush;
        const auto t0 = std::chrono::steady_clock::now();
        int code = 0;
        for (const auto& step : e.steps) {
            code = RunChild(step);
            if (code != 0) break;
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        results.push_back({e.label, code, secs});
    }
    std::error_code ec;
    std::filesystem::remove(tempDir / "oge_tests_export_check.exe", ec);
    std::filesystem::remove(tempDir / "oge_tests_demo_fisicas.oge", ec);
    std::filesystem::remove(tempDir / "oge_tests_demo_boge.oge", ec);

    int failed = 0;
    std::cout << "\n==================== RESUMEN ====================\n";
    for (const auto& r : results) {
        const bool ok = (r.code == 0);
        if (!ok) ++failed;
        std::cout << (ok ? "  [OK]    " : "  [FALLO] ") << r.label << "  (" << static_cast<int>(r.seconds) << " s)\n";
    }
    std::cout << "Total: " << (results.size() - failed) << " OK, " << failed << " con fallos.\n"
              << "(Las pruebas OMITIDAS por falta de archivos se listan dentro de cada bloque.)\n";
    return failed == 0 ? 0 : 1;
#else
    std::cerr << "--all solo esta disponible en Windows.\n";
    return 1;
#endif
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::strcmp(argv[1], "--help") == 0) {
        PrintHelp();
        return argc < 2 ? 1 : 0;
    }
    const std::string cmd = argv[1];
    if (cmd == "--all") return RunAll();

    // Construct the skip list before registering the handler so it outlives it.
    (void)oge::test::SkippedChecks();
    std::atexit([] { oge::test::PrintSkipSummary(); });

    const std::string arg = (argc >= 3) ? argv[2] : std::string();
    const bool hasArg = (argc >= 3);

    if (cmd == "--verify-boge-calibration") return RunBogeCalibrationBenchmark();
    if (cmd == "--verify-character") return RunCharacterAlsSelfTest();
    if (cmd == "--verify-ogre") return RunLightBakeAndMaterialSelfTest();
    if (cmd == "--verify-ogre-demos") return RunOgreDemosSelfTest();
    if (cmd == "--verify-triggers") return RunTriggerSystemSelfTest();
    if (cmd == "--verify-character-controls") return RunCharacterControlsSelfTest();
    if (cmd == "--verify-environment") return RunEnvironmentSelfTest();
    if (cmd == "--verify-audio") return RunAudioSelfTest();
    if (cmd == "--verify-zego") return RunZegoSelfTest(hasArg ? arg : std::string());
    if (cmd == "--verify-zego-vivo") return RunZegoLiveSelfTest(hasArg ? arg : std::string());
    if (cmd == "--verify-addons") return RunAddonsSelfTest(hasArg ? arg : std::string());
    if (hasArg && cmd == "--generate-ogre-demos") return RunOgreDemoFilesGenerator(arg);
    if (cmd == "--verify-cinematics") return RunCinematicsSelfTest(hasArg ? arg : std::string());
    if (cmd == "--verify-pego-audio") return RunPegoAndAudioSelfTest();
    if (cmd == "--verify-terrain") return RunTerrainSelfTest();
    if (cmd == "--verify-bases") return RunBasesSelfTest();
    if (cmd == "--verify-extras-base") return RunExtrasBaseSelfTest();
    if (hasArg && cmd == "--make-extras-base") return RunMakeExtrasBase(arg);
    if (hasArg && cmd == "--generate-extras-base-demo") return RunExtrasBaseDemoGenerator(arg);
    if (hasArg && cmd == "--generate-bases-demo") return GenerateBasesDemo(arg);
    if (cmd == "--style-hash") return RunStyleHash();
    if (hasArg && cmd == "--make-base") return RunMakeBase(arg);
    if (hasArg && cmd == "--read-base") return RunReadBase(arg);
    if (cmd == "--verify-city") return RunCitySelfTest();
    if (cmd == "--verify-extras") return RunExtrasSelfTest();
    if (cmd == "--verify-selection") return RunSelectionSelfTest();
    if (cmd == "--verify-noge") return RunNogeSelfTest();
    if (hasArg && cmd == "--generate-noge-demo") return RunNogeDemoGenerator(arg);
    if (hasArg && cmd == "--scene-shot") return RunSceneShots(arg);
    if (hasArg && cmd == "--generate-selection-demo") return RunSelectionDemoGenerator(arg);
    if (hasArg && cmd == "--extras-shot") return RunExtrasShots(arg);
    if (hasArg && cmd == "--extras-panel-shot") return RunExtrasPanelShot(arg);
    if (hasArg && cmd == "--generate-extras-demo") return RunExtrasDemoGenerator(arg);
    if (hasArg && cmd == "--generate-city-demo") return GenerateCityDemo(arg);
    if (hasArg && cmd == "--city-film") return RunCityFilm(arg);
    if (hasArg && cmd == "--city-shot") return RunCityShots(arg);
    if (hasArg && cmd == "--generate-terrain-demo") return GenerateTerrainDemo(arg);
    if (hasArg && cmd == "--terrain-places") return ListTerrainPlaces(std::atoi(arg.c_str()));
    if (hasArg && cmd == "--terrain-film") return RunTerrainFilm(arg);
    if (hasArg && cmd == "--terrain-shot") return RunTerrainShots(arg);
    if (hasArg && cmd == "--verify-demo") return RunHeadlessPhysicsVerification(arg);
    if (hasArg && cmd == "--verify-blend") return RunBlendImportVerification(arg);
    if (hasArg && cmd == "--generate-pego-demos") return RunPegoDemoFilesGenerator(arg);
    if (hasArg && cmd == "--verify-exr") return RunExrVerification(arg);
    if (hasArg && cmd == "--verify-export") return RunExportVerification(arg);
    if (hasArg && cmd == "--generate-demo") return RunDemoGenerator(arg);
    if (hasArg && cmd == "--generate-character-demo") return RunCharacterDemoGenerator(arg);
    if (hasArg && cmd == "--generate-boge-demo") return RunBogeDestructionDemoGenerator(arg);

    std::cerr << "Comando desconocido o falta el archivo: " << cmd << "\n\n";
    PrintHelp();
    return 1;
}
