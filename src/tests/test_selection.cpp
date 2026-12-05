// Moving objects in OGE: several at once, meshes that come from Blender, and what Blender sync does with that move.

#include "tests/self_tests.hpp"
#include "editor/editor_actions.hpp"

#include "animation/scene_evaluator.hpp"
#include "import/blend_importer.hpp"
#include "physics/physics_world.hpp"
#include "scene/oge_format.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <cctype>
#include <cmath>
#include <iostream>
#include <memory>
#include <string>

namespace oge_editor {

namespace {

bool g_ok = true;

void Check(bool ok, const std::string& what) {
    std::cout << (ok ? "  [OK]    " : "  [FALLA] ") << what << "\n";
    g_ok &= ok;
}

bool Near(const glm::vec3& a, const glm::vec3& b, float eps = 1e-3f) {
    return glm::length(a - b) < eps;
}

oge::SceneObject Box(uint32_t id, const std::string& name, const glm::vec3& at, bool fromBlender) {
    oge::SceneObject o;
    o.id = id;
    o.name = name;
    o.shape = oge::ShapeType::Box;
    o.halfExtents = glm::vec3(0.5f);
    o.position = o.initialPosition = o.localPosition = at;
    o.fromBlendSource = fromBlender;
    o.materialId = id;
    return o;
}

/// Location X: 0 at frame 0, 10 at frame 100.
void AnimateX(oge::SceneObject& o) {
    oge::AnimationChannel ch;
    ch.property = oge::AnimTargetProperty::Location;
    ch.arrayIndex = 0;
    ch.keyframes.push_back({0.0f, 0.0f});
    ch.keyframes.push_back({100.0f, 10.0f});
    o.animationChannels.push_back(ch);
}

/// What Blender would send now: the same objects, maybe somewhere else.
oge::Scene BlenderVersion(float boxY) {
    oge::Scene b;
    b.objects.push_back(Box(1, "Caja", {0.0f, boxY, 0.0f}, true));
    oge::SceneObject anim = Box(2, "Animada", {0.0f, -3.0f, 0.0f}, true);
    AnimateX(anim);
    b.objects.push_back(anim);
    oge::SceneObject child = Box(4, "Hija", {0.0f, 0.0f, 2.0f}, true);
    child.parentId = 1;
    b.objects.push_back(child);
    return b;
}

void Drag(GLFWwindow* win, AppState& s, Transform3DMode mode, int axis, double dx, double dy) {
    const uint32_t active = s.selectedObjectId;
    StartModalTransform(win, s, *s.scene.FindById(active), mode);
    s.transformAxis = axis;
    ApplyModal3DTransform(win, s, s.transformStartMouseX + dx, s.transformStartMouseY + dy);
}

} // namespace

int RunSelectionSelfTest() {
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    GLFWwindow* win = glfwCreateWindow(1280, 720, "OGE_Seleccion", nullptr, nullptr);
    if (!win) return 1;
    oge::PhysicsWorld::InitializeEngineGlobals();
    auto holder = std::make_unique<AppState>();
    AppState& s = *holder;
    oge::Scene& sc = s.scene;
    sc.objects.push_back(Box(1, "Caja", {0.0f, 0.0f, 0.0f}, true));
    oge::SceneObject anim = Box(2, "Animada", {0.0f, -3.0f, 0.0f}, true);
    AnimateX(anim);
    sc.objects.push_back(anim);
    sc.objects.push_back(Box(3, "CajaDeOGE", {0.0f, 3.0f, 0.0f}, false));
    oge::SceneObject child = Box(4, "Hija", {0.0f, 0.0f, 2.0f}, true);
    child.parentId = 1;
    sc.objects.push_back(child);
    sc.timeline.currentFrame = 0.0f;
    oge::EvaluateSceneAtFrame(sc, 0.0f);
    s.camera.FrameScene(glm::vec3(0.0f), 12.0f, -1.2f, 0.5f);

    std::cout << "\n=== Mover objetos: varios a la vez y mallas de Blender ===\n";
    Check(SupportsFreeViewportTransform(sc.objects[0]) && SupportsScaleTransform(sc.objects[0]),
          "Las mallas que vienen de Blender se pueden mover, girar y escalar");

    // Shift + click on three objects
    s.SelectOnly(1);
    s.ToggleSelected(2);
    s.ToggleSelected(3);
    s.ToggleSelected(1); // Already selected but not active: becomes the active one
    Check(s.selectedObjectId == 1 && s.SelectedObjectIds().size() == 3, "Shift + clic suma objetos y cambia el activo");

    // G along X with the three of them
    Drag(win, s, Transform3DMode::Grab, 0, 140.0, 0.0);
    const float moved = sc.FindById(1)->position.x;
    s.ConfirmTransform();
    oge::EvaluateSceneAtFrame(sc, 0.0f);
    const oge::SceneObject* a = sc.FindById(1);
    const oge::SceneObject* b = sc.FindById(2);
    const oge::SceneObject* c = sc.FindById(3);
    const oge::SceneObject* d = sc.FindById(4);
    Check(std::abs(moved) > 0.2f && Near(a->position, {moved, 0, 0}) && Near(b->position, {moved, -3, 0}) && Near(c->position, {moved, 3, 0}),
          "G + X mueve los tres objetos lo mismo y solo en X");
    Check(Near(d->position, {moved, 0, 2}), "La hija sigue al padre aunque no esté seleccionada");
    Check(a->ogeMoved && a->ogeMoveBaked && b->ogeMoved && !b->ogeMoveBaked && !c->ogeMoved,
          "Se recuerda el movimiento de las mallas de Blender (también la animada)");
    oge::EvaluateSceneAtFrame(sc, 100.0f);
    Check(Near(sc.FindById(2)->position, {10.0f + moved, -3, 0}), "La animada sigue su animación, desplazada");
    oge::EvaluateSceneAtFrame(sc, 0.0f);

    // Blender saves again: the box was moved there too
    {
        int added = 0, updated = 0, removed = 0;
        s.MergeSyncedBlendScene(BlenderVersion(5.0f), added, updated, removed, false);
        oge::EvaluateSceneAtFrame(sc, 0.0f);
        Check(updated == 3 && Near(sc.FindById(1)->position, {moved, 5, 0}),
              "Al sincronizar con Blender se suma lo movido en OGE a lo movido en Blender");
        Check(Near(sc.FindById(2)->position, {moved, -3, 0}) && Near(sc.FindById(4)->position, {moved, 5, 2}),
              "... también en la animada y en la hija");
        Check(Near(sc.FindById(3)->position, {moved, 3, 0}), "Los objetos creados en OGE no cambian");
    }

    // Save and open
    {
        std::vector<uint8_t> bytes;
        oge::Scene back;
        const bool io = oge::SerializeSceneToBytes(sc, bytes) && oge::DeserializeSceneFromBytes(bytes.data(), bytes.size(), "seleccion", back);
        const oge::SceneObject* ba = io ? back.FindById(1) : nullptr;
        const oge::SceneObject* bb = io ? back.FindById(2) : nullptr;
        Check(ba && bb && ba->ogeMoved && ba->ogeMoveBaked && Near(ba->ogeMovePos, {moved, 0, 0}) && bb->ogeMoved && !bb->ogeMoveBaked,
              "Se guarda en el proyecto (formato v32)");
        if (bb) {
            oge::EvaluateSceneAtFrame(back, 0.0f);
            Check(Near(back.FindById(2)->position, {moved, -3, 0}), "Al abrir el proyecto queda donde estaba");
        }
    }

    // Undo
    {
        const glm::vec3 before = sc.FindById(3)->position;
        s.SelectOnly(3);
        Drag(win, s, Transform3DMode::Grab, 1, 0.0, -120.0);
        s.ConfirmTransform();
        const bool movedNow = !Near(sc.FindById(3)->position, before);
        s.PerformUndo(false);
        Check(movedNow && Near(sc.FindById(3)->position, before), "Ctrl + Z deshace el movimiento");
    }

    // R around the middle of two objects
    {
        s.SelectOnly(3);
        s.ToggleSelected(1);
        const glm::vec3 p1 = sc.FindById(1)->position, p3 = sc.FindById(3)->position;
        const glm::vec3 mid = 0.5f * (p1 + p3);
        Drag(win, s, Transform3DMode::Rotate, 2, 90.0, 0.0);
        s.ConfirmTransform();
        const glm::vec3 q1 = sc.FindById(1)->position, q3 = sc.FindById(3)->position;
        const float turn = std::abs(glm::dot(sc.FindById(1)->rotation, sc.FindById(3)->rotation));
        Check(Near(0.5f * (q1 + q3), mid) && std::abs(glm::length(q1 - mid) - glm::length(p1 - mid)) < 1e-3f && !Near(q1, p1) &&
              std::abs(q1.z - p1.z) < 1e-4f && turn > 0.9999f,
              "R + Z gira los dos alrededor de su centro");
    }

    // Esc / right click
    {
        s.SelectOnly(1);
        s.ToggleSelected(2);
        const glm::vec3 p1 = sc.FindById(1)->position;
        const glm::vec3 m2 = sc.FindById(2)->ogeMovePos;
        Drag(win, s, Transform3DMode::Scale, -1, 80.0, 0.0);
        const bool grew = sc.FindById(1)->scale.x > 1.01f;
        s.CancelTransform();
        Check(grew && Near(sc.FindById(1)->position, p1) && Near(sc.FindById(1)->scale, glm::vec3(1.0f)) && Near(sc.FindById(2)->ogeMovePos, m2),
              "Esc devuelve todo a su sitio");
    }

    // Box and A
    {
        int w = 0, h = 0;
        glfwGetWindowSize(win, &w, &h);
        const int all = SelectObjectsInBox(s, win, {0.0f, 0.0f}, {static_cast<float>(w), static_cast<float>(h)}, false, false);
        Check(all == 4 && s.SelectedObjectIds().size() == 4, "Un recuadro sobre toda la vista selecciona los 4 objetos");
        SelectObjectsInBox(s, win, {0.0f, 0.0f}, {static_cast<float>(w), static_cast<float>(h)}, false, true);
        Check(s.SelectedObjectIds().empty(), "Ctrl + recuadro los quita");
        SelectObjectsInBox(s, win, {0.0f, 0.0f}, {4.0f, 4.0f}, false, false);
        Check(s.SelectedObjectIds().empty(), "Un recuadro en una esquina vacía no selecciona nada");
        SelectAllObjects(s, true);
        const size_t n = s.SelectedObjectIds().size();
        SelectAllObjects(s, false);
        Check(n == 4 && s.SelectedObjectIds().empty(), "A selecciona todo y Alt + A nada");
    }

    glfwDestroyWindow(win);
    std::cout << (g_ok ? "[OGE] Seleccion y movimiento: OK\n" : "[OGE] Seleccion y movimiento: FALLA\n");
    return g_ok ? 0 : 1;
}

} // namespace oge_editor

namespace oge_editor {

// Demo: the scene of demo_blender_uv.blend (it links itself again when opened from demo_scenes) with two models moved in OGE.
int RunSelectionDemoGenerator(const std::string& path) {
    oge::Scene scene;
    std::string err;
    if (!oge::ImportBlendScene("demo_scenes/demo_blender_uv.blend", scene, &err)) {
        std::cerr << "[OGE] No se pudo importar demo_blender_uv.blend (hace falta Blender): " << err << "\n";
        return 1;
    }
    scene.name = "demo_blender_uv";
    scene.linkedBlendPath.clear(); // Found again next to the .oge, on any PC
    scene.sourcePath.clear();
    int moved = 0;
    for (auto& o : scene.objects) {
        std::string low = o.name;
        for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        const bool floor = low.find("plane") != std::string::npos || low.find("suelo") != std::string::npos || low.find("floor") != std::string::npos;
        if (o.shape != oge::ShapeType::Mesh || o.HasLivePlacement() || floor || moved >= 2) continue;
        std::cout << "[OGE] Movido en OGE: " << o.name << "\n";
        o.ogeMoved = o.ogeMoveBaked = true;
        o.ogeMovePos = glm::vec3(0.0f, moved == 0 ? 2.5f : -2.5f, 0.0f);
        o.ogeMoveRot = glm::angleAxis(glm::radians(moved == 0 ? 30.0f : -30.0f), glm::vec3(0.0f, 0.0f, 1.0f));
        o.position = o.initialPosition = o.localPosition = o.position + o.ogeMovePos;
        o.rotation = o.initialRotation = o.localRotation = glm::normalize(o.ogeMoveRot * o.rotation);
        o.localEulerXYZ = oge::QuaternionToEulerXYZ(o.rotation);
        o.hasQuaternionChannels = true;
        ++moved;
    }
    if (!oge::SaveOgeScene(path, scene, &err)) {
        std::cerr << "[OGE] " << err << "\n";
        return 1;
    }
    std::cout << "[OGE] Demo de modelos de Blender movidos en OGE: " << path << " (" << moved << " movidos)\n";
    return moved > 0 ? 0 : 1;
}

} // namespace oge_editor
