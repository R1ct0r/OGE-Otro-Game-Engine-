// Pestana PEGO: fisicas globales y por objeto (JoltPhysics), triggers y agua.
// Moved verbatim from src/ui/editor_ui.cpp during the Step 3 reorganisation (no behaviour change).

#include "ui/editor_ui.hpp"

#include "physics/boge_world.hpp"
#include "physics/fego_fluid.hpp"
#include "physics/physics_world.hpp"
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <unordered_set>
#include "ui/editor_ui_internal.hpp"

namespace oge {

using namespace ui_detail;

void EditorUI::DrawInspectorTabPego(InspectorTabContext& ctx) {
    [[maybe_unused]] Scene& scene = ctx.scene;
    [[maybe_unused]] SceneObject*& selectedObject = ctx.selectedObject;
    [[maybe_unused]] const OgreMaterialLibrary& materials = ctx.materials;
    [[maybe_unused]] const TextureManager& textures = ctx.textures;
    [[maybe_unused]] RenderMode& renderMode = ctx.renderMode;
    [[maybe_unused]] float& ogreBloomIntensity = ctx.ogreBloomIntensity;
    [[maybe_unused]] float& ogreBlurIntensity = ctx.ogreBlurIntensity;
    [[maybe_unused]] float& topY = ctx.topY;
    [[maybe_unused]] UIActions& actions = ctx.actions;

    [[maybe_unused]] auto hint = [](const char* text) {
        ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX());
        ImGui::TextDisabled("%s", text);
        ImGui::PopTextWrapPos();
    };

    activeInspectorTabIdx_ = 0;
    ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "PEGO - Físicas Globales");
    ImGui::SetNextItemWidth(135.0f);
    if (ImGui::DragFloat("Gravedad Z", &scene.pegoGlobal.gravityZ, 0.1f, -40.0f, 20.0f, "%.2f m/s2")) {
        actions.globalGravityChanged = true;
    }
    if (ImGui::Button("Tierra")) { scene.pegoGlobal.gravityZ = -9.81f; actions.globalGravityChanged = true; }
    ImGui::SameLine();
    if (ImGui::Button("Luna")) { scene.pegoGlobal.gravityZ = -1.62f; actions.globalGravityChanged = true; }
    ImGui::SameLine();
    if (ImGui::Button("Cero")) { scene.pegoGlobal.gravityZ = 0.0f; actions.globalGravityChanged = true; }
    hint("Aceleración vertical que atrae los cuerpos hacia el suelo.");

    const char* substepsLabels[] = {"60 Hz (Estándar)", "120 Hz (Alta)", "240 Hz (Máxima)"};
    int subIdx = (scene.pegoGlobal.solverSubsteps >= 4) ? 2 : (scene.pegoGlobal.solverSubsteps >= 2 ? 1 : 0);
    ImGui::SetNextItemWidth(150.0f);
    if (ImGui::Combo("Precisión", &subIdx, substepsLabels, 3)) {
        scene.pegoGlobal.solverSubsteps = (subIdx == 2) ? 4 : (subIdx == 1 ? 2 : 1);
    }
    hint("Sub-pasos de cálculo; súbelo si objetos rápidos atraviesan paredes.");

    ImGui::Checkbox("Simulación Activa", &scene.pegoGlobal.simulationActive);
    ImGui::SameLine();
    if (ImGui::Button("Reiniciar")) {
        actions.physicsRebuildRequested = true;
    }

    ImGui::Separator();

    if (!selectedObject) {
        hint("Selecciona un objeto en el espacio 3D para asignarle físicas Jolt, o usa Shift+A para agregar un Trigger.");
    } else if (selectedObject->shape == ShapeType::Light ||
               selectedObject->shape == ShapeType::Audio ||
               selectedObject->shape == ShapeType::Curve ||
               selectedObject->shape == ShapeType::Empty) {
        ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.22f, 1.0f), "%s", selectedObject->name.c_str());
        hint("Este tipo de objeto no usa cuerpo físico PEGO.");
    } else if (selectedObject->shape == ShapeType::Trigger) {
        ImGui::TextColored(ImVec4(0.32f, 0.92f, 0.56f, 1.0f), "Trigger: %s", selectedObject->name.c_str());
        hint("Sensor sin colisión sólida: detecta cuando objetos o el personaje entran a su volumen.");

        const char* trigActions[] = {
            "Solo Detectar",
            "Impulsar Arriba (Salto)",
            "Zona Gravedad Cero",
            "Teletransportar al Inicio",
            "Activar Sonido (Audio)",
            "Box de Nado (Agua)",
            "Trigger Pared (Manos)",
            "Trigger de Interacción (F)",
            "Iniciador de Animación",
            "Reproducir Cinemática"
        };
        int actIdx = static_cast<int>(selectedObject->trigger.action);
        ImGui::SetNextItemWidth(188.0f);
        if (ImGui::Combo("Acción", &actIdx, trigActions, 10)) {
            selectedObject->trigger.action = static_cast<TriggerActionType>(actIdx);
        }
        if (selectedObject->trigger.action == TriggerActionType::ImpulseUp) {
            ImGui::SetNextItemWidth(155.0f);
            ImGui::DragFloat("Impulso Z", &selectedObject->trigger.strength, 0.25f, 1.0f, 50.0f, "%.1f m/s");
            hint("Velocidad vertical aplicada al objeto o personaje que entra en la zona.");
        } else if (selectedObject->trigger.action == TriggerActionType::PlayCinematic) {
            const int32_t current = selectedObject->trigger.cinematicNumber;
            ImGui::SetNextItemWidth(175.0f);
            if (ImGui::BeginCombo("Cinemática", current > 0 ? std::to_string(current).c_str() : "(Ninguna)")) {
                for (const auto& c : scene.cinematics) {
                    if (ImGui::Selectable(std::to_string(c.number).c_str(), c.number == current)) selectedObject->trigger.cinematicNumber = c.number;
                }
                ImGui::EndCombo();
            }
            ImGui::Checkbox("Solo una vez", &selectedObject->trigger.cinematicOnce);
        } else if (selectedObject->trigger.action == TriggerActionType::TriggerAudio) {
            std::string previewAudio = "(Ninguno)";
            for (const auto& ao : scene.objects) {
                if (ao.shape == ShapeType::Audio && ao.id == selectedObject->trigger.targetAudioObjectId) {
                    previewAudio = ao.name;
                    break;
                }
            }
            ImGui::SetNextItemWidth(175.0f);
            if (ImGui::BeginCombo("Sonido", previewAudio.c_str())) {
                for (auto& ao : scene.objects) {
                    if (ao.shape != ShapeType::Audio) continue;
                    const bool isSel = (ao.id == selectedObject->trigger.targetAudioObjectId);
                    if (ImGui::Selectable(ao.name.c_str(), isSel)) {
                        selectedObject->trigger.targetAudioObjectId = ao.id;
                        ao.audio.playOnTriggerOnly = true;
                        ao.audio.linkedTriggerId = selectedObject->id;
                        ao.audio.hasTriggeredOnce = false;
                    }
                }
                ImGui::EndCombo();
            }
            const char* audioActivations[] = {"Al entrar", "Con tecla F", "Al entrar o con F"};
            int activationIdx = static_cast<int>(selectedObject->trigger.audioActivation);
            ImGui::SetNextItemWidth(175.0f);
            if (ImGui::Combo("Se activa", &activationIdx, audioActivations, 3)) {
                selectedObject->trigger.audioActivation = static_cast<TriggerAudioActivation>(activationIdx);
            }
            hint("Solo reproduce el audio vinculado a este Box Trigger (sin reiniciar audios ambiente).");
            if (selectedObject->trigger.audioActivation != TriggerAudioActivation::OnInteract) {
                hint("Al entrar: lo activan el personaje y los objetos en movimiento (pelotas, cajas, escombros).");
            }
            if (selectedObject->trigger.audioActivation != TriggerAudioActivation::OnEnter) {
                hint("Tecla F: con el personaje dentro de la zona. Para repetirlo, desmarca \"Sonar solo una vez\" en el sonido.");
            }
        } else if (selectedObject->trigger.action == TriggerActionType::InteractCharacter) {
            std::string previewTgt = "(Ninguno)";
            for (const auto& cand : scene.objects) {
                if (cand.id == selectedObject->trigger.targetObjectId && cand.id != selectedObject->id) {
                    previewTgt = cand.name;
                    break;
                }
            }
            ImGui::SetNextItemWidth(175.0f);
            ImGui::BeginDisabled(selectedObject->trigger.lockedToObject);
            if (ImGui::BeginCombo("Objetivo (F)", previewTgt.c_str())) {
                if (ImGui::Selectable("(Ninguno)", selectedObject->trigger.targetObjectId == 0)) {
                    selectedObject->trigger.targetObjectId = 0;
                }
                for (const auto& cand : scene.objects) {
                    if (cand.id == selectedObject->id || cand.shape == ShapeType::Trigger) continue;
                    if (ImGui::Selectable(cand.name.c_str(), cand.id == selectedObject->trigger.targetObjectId)) {
                        selectedObject->trigger.targetObjectId = cand.id;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            int modeIdx = static_cast<int>(selectedObject->trigger.interactPlayMode);
            const char* interactModes[] = {
                "Reproducir",
                "Reproducir y Reversa"
            };
            ImGui::SetNextItemWidth(175.0f);
            if (ImGui::Combo("Modo Animación", &modeIdx, interactModes, 2)) {
                selectedObject->trigger.interactPlayMode = (modeIdx == 1)
                    ? TriggerInteractPlayMode::PlayAndReverse
                    : TriggerInteractPlayMode::PlayOnce;
            }
            if (selectedObject->trigger.interactPlayMode == TriggerInteractPlayMode::PlayOnce) {
                ImGui::Checkbox("Alternar estado al pulsar F", &selectedObject->trigger.togglePlayOnInteract);
            }

            const bool hasTarget = (selectedObject->trigger.targetObjectId != 0);
            if (selectedObject->trigger.lockedToObject && hasTarget) {
                ImGui::TextColored(ImVec4(0.32f, 0.92f, 0.54f, 1.0f), "Fijado permanentemente a: %s", previewTgt.c_str());
                ImGui::BeginDisabled(true);
                ImGui::Button("Fijado a Objeto", ImVec2(175.0f, 24.0f));
                ImGui::EndDisabled();
                const SceneObject* tgtObj = scene.FindById(selectedObject->trigger.targetObjectId);
                if (tgtObj != nullptr && materials.HasAnyVideoMaterial(tgtObj->materialId, tgtObj->materialSlots)) {
                    ImGui::Checkbox("Reproducir Video", &selectedObject->trigger.playVideoOnInteract);
                    hint("Reproduce en bucle los videos de los materiales de este objeto al pulsar F.");
                }
            } else {
                ImGui::BeginDisabled(!hasTarget);
                if (ImGui::Button("Fijar a Objeto", ImVec2(175.0f, 24.0f))) {
                    actions.lockTriggerToObjectRequested = true;
                    actions.targetLockTriggerId = selectedObject->id;
                }
                ImGui::EndDisabled();
            }
            hint("El objeto inicia pausado en Modo Prueba/Juego y reproduce su animación al interactuar (F). 'Reproducir y Reversa' espera 1s tras salir y revierte al estado original. 'Fijar a Objeto' vincula para siempre este trigger al objeto y evita que Shift+S futuros lo muevan.");
        } else if (selectedObject->trigger.action == TriggerActionType::AnimationTrigger) {
            std::string previewAnim = "(Ninguna malla animada)";
            for (const auto& cand : scene.objects) {
                if (cand.id == selectedObject->trigger.targetObjectId) {
                    previewAnim = cand.name;
                    break;
                }
            }
            int animatedCount = 0;
            ImGui::SetNextItemWidth(185.0f);
            if (ImGui::BeginCombo("Malla Animada", previewAnim.c_str())) {
                if (ImGui::Selectable("(Ninguna)", selectedObject->trigger.targetObjectId == 0)) {
                    selectedObject->trigger.targetObjectId = 0;
                }
                for (const auto& cand : scene.objects) {
                    if (cand.id == selectedObject->id) continue;
                    const bool hasAnim = !cand.animationChannels.empty() || !cand.meshFrames.empty() ||
                                         !cand.drivers.empty() || cand.kinematicBehavior != KinematicBehavior::None;
                    if (!hasAnim) continue;
                    ++animatedCount;
                    if (ImGui::Selectable(cand.name.c_str(), cand.id == selectedObject->trigger.targetObjectId)) {
                        selectedObject->trigger.targetObjectId = cand.id;
                    }
                }
                ImGui::EndCombo();
            }
            if (animatedCount == 0 && selectedObject->trigger.targetObjectId == 0) {
                hint("No hay mallas con animación en la escena (importa o añade keyframes primero).");
            }
            ImGui::Checkbox("Reproducir en Bucle (Loop)", &selectedObject->trigger.animTriggerLoop);
            if (!selectedObject->trigger.animTriggerLoop) {
                int autoModeIdx = (selectedObject->trigger.interactPlayMode == TriggerInteractPlayMode::PlayAndReverse) ? 1 : 0;
                const char* autoModes[] = {"Quedarse al final", "Volver al inicio al salir"};
                ImGui::SetNextItemWidth(175.0f);
                if (ImGui::Combo("Al Terminar", &autoModeIdx, autoModes, 2)) {
                    selectedObject->trigger.interactPlayMode = (autoModeIdx == 1)
                        ? TriggerInteractPlayMode::PlayAndReverse
                        : TriggerInteractPlayMode::PlayOnce;
                }
            }
            hint("Iniciador automático: entra al Box Trigger y reproduce la animación sin pulsar ninguna tecla. Sin Bucle se reproduce una vez; con 'Volver al inicio al salir' regresa 1 s después de que salgas (ideal para ascensores y puertas automáticas).");
        } else if (selectedObject->trigger.action == TriggerActionType::WaterSwimVolume) {
            hint("Superficie superior = nivel del agua. El personaje flotará y nadará al sumergirse.");
        } else if (selectedObject->trigger.action == TriggerActionType::WallTouchIK) {
            if (selectedObject->trigger.lockedToObject && selectedObject->trigger.targetObjectId != 0) {
                const SceneObject* tgt = scene.FindById(selectedObject->trigger.targetObjectId);
                ImGui::TextColored(
                    ImVec4(0.32f, 0.92f, 0.54f, 1.0f),
                    "Fijado a: %s%s",
                    tgt ? tgt->name.c_str() : "(Objeto)",
                    selectedObject->trigger.matchTargetShape ? " [Forma copiada]" : ""
                );
            }
            hint("Activa IK procedural de brazos/manos para tocar muros cercanos.");
        }

        ImGui::Text("Objetos dentro: %d", selectedObject->trigger.activeOverlapCount);
        if (!selectedObject->trigger.lastEnteredName.empty()) {
            ImGui::TextDisabled("Último: %s", selectedObject->trigger.lastEnteredName.c_str());
        }
        hint("G: Mover | R: Rotar | S: Escalar | Shift+S sobre una malla mueve el Trigger a su centro de masa.");
    } else if (selectedObject->shape == ShapeType::GodRay) {
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.36f, 1.0f), "GodRay Volumétrico: %s", selectedObject->name.c_str());
        ImGui::ColorEdit3("Color Rayos", &selectedObject->godRay.color.x, ImGuiColorEditFlags_NoInputs);
        ImGui::SetNextItemWidth(145.0f);
        ImGui::SliderFloat("Intensidad", &selectedObject->godRay.intensity, 0.05f, 2.5f, "%.2f");
        ImGui::SetNextItemWidth(145.0f);
        ImGui::SliderFloat("Densidad Haces", &selectedObject->godRay.beamDensity, 0.1f, 1.5f, "%.2f");
        ImGui::SetNextItemWidth(145.0f);
        ImGui::SliderFloat("Suavidad Bordes", &selectedObject->godRay.edgeSoftness, 0.10f, 0.95f, "%.2f");
        ImGui::SetNextItemWidth(145.0f);
        ImGui::SliderFloat("Polvo Flotante", &selectedObject->godRay.dustSpeed, 0.0f, 2.0f, "%.2f");
        ImGui::Checkbox("Alinear con Sol/Luz", &selectedObject->godRay.alignToSunLight);
        if (!selectedObject->godRay.alignToSunLight) {
            ImGui::SetNextItemWidth(145.0f);
            ImGui::SliderFloat("Inclinación", &selectedObject->godRay.beamPitchDeg, 5.0f, 89.0f, "%.0f deg");
            ImGui::SetNextItemWidth(145.0f);
            ImGui::SliderFloat("Azimut", &selectedObject->godRay.beamYawDeg, -180.0f, 180.0f, "%.0f deg");
        }
        hint("Box Volumétrico PS2: usa G (mover), R (rotar), S (escalar) y Suprimir para eliminar.");
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.62f, 0.22f, 1.0f), "Objeto: %s", selectedObject->name.c_str());

        const char* physTypes[] = {
            "Sin Físicas",
            "Rígido Estático (Static)",
            "Rígido Dinámico (Dynamic)",
            "Rígido Cinemático (Kinematic)",
            "Cuerpo Blando (Soft Body)",
            "Articulado / Motor (Constraint)",
            "Volumen de Agua (Flotación)"
        };
        int pIdx = static_cast<int>(selectedObject->pegoType);
        ImGui::SetNextItemWidth(190.0f);
        if (ImGui::Combo("Física", &pIdx, physTypes, 7)) {
            const PegoPhysicsType prevType = selectedObject->pegoType;
            selectedObject->pegoType = static_cast<PegoPhysicsType>(pIdx);
            selectedObject->pegoPreset = PegoPreset::Custom;
            if (prevType == PegoPhysicsType::None || prevType == PegoPhysicsType::Static) {
                selectedObject->initialPosition = selectedObject->position;
                selectedObject->initialRotation = glm::normalize(selectedObject->rotation);
            }
            selectedObject->SyncMotionFromPegoType();
            actions.physicsRebuildRequested = true;
        }

        const char* typeDesc = "El objeto no participa en colisiones ni gravedad.";
        switch (selectedObject->pegoType) {
        case PegoPhysicsType::None:            typeDesc = "Sin simulación física (solo visual/animación)."; break;
        case PegoPhysicsType::Static:          typeDesc = "Inmóvil; ideal para suelos, muros y escenarios."; break;
        case PegoPhysicsType::Dynamic:         typeDesc = "Reacciona a gravedad, masa, empujes y choques."; break;
        case PegoPhysicsType::Kinematic:       typeDesc = "Se mueve por trayectoria/código empujando dinámicos."; break;
        case PegoPhysicsType::SoftBody:        typeDesc = "Malla deformable XPBD (telas, gelatina, inflables)."; break;
        case PegoPhysicsType::ConstraintMotor: typeDesc = "Cuerpo unido mediante bisagra, pistón o motor Jolt."; break;
        case PegoPhysicsType::WaterVolume:     typeDesc = "Fluido Jolt: aplica flotabilidad, arrastre y nado a objetos y personaje."; break;
        }
        hint(typeDesc);

        if (selectedObject->pegoType != PegoPhysicsType::None) {
            const char* presetNames[] = {
                "Personalizado", "Madera / Caja", "Metal Pesado", "Goma / Pelota",
                "Hielo Resbaladizo", "Piedra / Concreto", "Plataforma Móvil",
                "Tela / Bandera", "Gelatina / Esponja", "Pelota Inflable",
                "Cojín / Goma Blanda", "Puerta con Bisagra", "Molino Motorizado",
                "Pistón / Ascensor", "Péndulo / Cadena", "Unión Fija / Soldada",
                "Madera Flotante", "Agua Tranquila"
            };
            int preIdx = static_cast<int>(selectedObject->pegoPreset);
            ImGui::SetNextItemWidth(190.0f);
            if (ImGui::Combo("Preset", &preIdx, presetNames, 18)) {
                const auto chosen = static_cast<PegoPreset>(preIdx);
                if (chosen != PegoPreset::Custom) {
                    const PegoPhysicsType prevType = selectedObject->pegoType;
                    if (prevType == PegoPhysicsType::None || prevType == PegoPhysicsType::Static) {
                        selectedObject->initialPosition = selectedObject->position;
                        selectedObject->initialRotation = glm::normalize(selectedObject->rotation);
                    }
                    ApplyPegoPreset(*selectedObject, chosen);
                    actions.physicsRebuildRequested = true;
                } else {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                }
            }

            if (selectedObject->pegoType != PegoPhysicsType::SoftBody &&
                selectedObject->pegoType != PegoPhysicsType::WaterVolume) {
                const char* colNames[] = {
                    "Automático (Más Preciso)",
                    "Caja (BoxShape)",
                    "Esfera (SphereShape)",
                    "Cápsula (CapsuleShape)",
                    "Cilindro (CylinderShape)",
                    "Cápsula Afilada (Tapered)",
                    "Envolvente Convexa (Hull)",
                    "Malla Exacta (Triángulos)"
                };
                int colIdx = static_cast<int>(selectedObject->collisionShape);
                ImGui::SetNextItemWidth(190.0f);
                if (ImGui::Combo("Colisión", &colIdx, colNames, 8)) {
                    selectedObject->collisionShape = static_cast<PegoCollisionShape>(colIdx);
                    actions.physicsRebuildRequested = true;
                }
                hint("Automático elige la forma Jolt más fiel (Mesh exacta si es estático o ConvexHull si es dinámico).");
            }

            ImGui::Separator();

            if (selectedObject->pegoType == PegoPhysicsType::Dynamic ||
                selectedObject->pegoType == PegoPhysicsType::ConstraintMotor) {
                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::DragFloat("Masa (kg)", &selectedObject->material.massKg, 0.25f, 0.05f, 2000.0f, "%.2f kg")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Peso real en kilogramos; define inercia y fuerza de impacto.");

                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::SliderFloat("Gravedad x", &selectedObject->material.gravityFactor, 0.0f, 3.0f, "%.2f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Multiplicador individual de gravedad (0 = flota, 1 = normal).");

                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::SliderFloat("Flotabilidad", &selectedObject->material.waterBuoyancyScale, 0.1f, 3.5f, "%.2f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                }
                hint(">1.0 hace que este objeto flote en volúmenes de agua PEGO.");
            }

            if (selectedObject->pegoType == PegoPhysicsType::WaterVolume) {
                ImGui::TextColored(ImVec4(0.32f, 0.82f, 1.0f, 1.0f), "Parámetros de Agua (PEGO)");
                ImGui::SetNextItemWidth(145.0f);
                ImGui::SliderFloat("Flotación Agua", &selectedObject->water.buoyancy, 0.2f, 4.0f, "%.2f");
                ImGui::SetNextItemWidth(145.0f);
                ImGui::SliderFloat("Arrastre Lineal", &selectedObject->water.linearDrag, 0.0f, 3.0f, "%.2f");
                ImGui::SetNextItemWidth(145.0f);
                ImGui::SliderFloat("Arrastre Angular", &selectedObject->water.angularDrag, 0.0f, 3.0f, "%.2f");
                ImGui::SetNextItemWidth(165.0f);
                ImGui::DragFloat3("Corriente (m/s)", &selectedObject->water.fluidVelocity.x, 0.1f, -15.0f, 15.0f, "%.1f");
                hint("Cualquier cuerpo dinámico que caiga aquí flotará según su densidad y la corriente.");
            }

            if (selectedObject->pegoType != PegoPhysicsType::SoftBody &&
                selectedObject->pegoType != PegoPhysicsType::WaterVolume) {
                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::SliderFloat("Fricción", &selectedObject->material.friction, 0.0f, 1.5f, "%.2f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Resistencia al deslizamiento al rozar otras superficies.");

                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::SliderFloat("Rebote", &selectedObject->material.restitution, 0.0f, 1.0f, "%.2f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Restitución elástica tras un choque (0 = seco, 1 = rebote total).");
            }

            if (selectedObject->pegoType == PegoPhysicsType::Dynamic ||
                selectedObject->pegoType == PegoPhysicsType::ConstraintMotor) {
                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::SliderFloat("Amort. Lineal", &selectedObject->material.linearDamping, 0.0f, 1.0f, "%.2f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Freno gradual del desplazamiento (resistencia del aire).");
            }

            if (selectedObject->pegoType == PegoPhysicsType::Kinematic) {
                const char* kinModes[] = {"Ninguno", "Girar en Z", "Oscilar X", "Oscilar Y", "Oscilar Z"};
                int km = static_cast<int>(selectedObject->kinematicBehavior);
                ImGui::SetNextItemWidth(145.0f);
                if (ImGui::Combo("Movimiento", &km, kinModes, 5)) {
                    selectedObject->kinematicBehavior = static_cast<KinematicBehavior>(km);
                    selectedObject->pegoPreset = PegoPreset::Custom;
                }
                ImGui::SetNextItemWidth(135.0f);
                ImGui::DragFloat("Velocidad", &selectedObject->kinematicSpeed, 0.1f, -20.0f, 20.0f, "%.2f");
                if (selectedObject->kinematicBehavior >= KinematicBehavior::OscillateX) {
                    ImGui::SetNextItemWidth(135.0f);
                    ImGui::DragFloat("Amplitud (m)", &selectedObject->kinematicAmplitude, 0.1f, 0.0f, 30.0f, "%.2f m");
                }
                hint("Define desplazamiento o giro continuo de plataformas cinemáticas.");
            }

            if (selectedObject->pegoType == PegoPhysicsType::SoftBody) {
                ImGui::TextColored(ImVec4(0.55f, 0.88f, 1.0f, 1.0f), "Cuerpo Blando (Soft Body)");
                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::DragFloat("Presión", &selectedObject->softBody.pressure, 2.0f, 0.0f, 300.0f, "%.1f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Presión de aire interno (>0 mantiene el volumen como un globo).");

                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::SliderFloat("Flexibilidad", &selectedObject->softBody.stiffness, 0.0001f, 0.05f, "%.4f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Compliance XPBD: más bajo = más rígido; más alto = más elástico.");

                ImGui::SetNextItemWidth(135.0f);
                if (ImGui::SliderFloat("Amort. Blando", &selectedObject->softBody.damping, 0.0f, 0.8f, "%.2f")) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                if (ImGui::Checkbox("Fijar borde superior", &selectedObject->softBody.fixTopEdge)) {
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }
                hint("Inmoviliza los vértices superiores (ideal para telas y banderas).");
            }

            if (selectedObject->pegoType == PegoPhysicsType::ConstraintMotor) {
                ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f), "Constraint & Motor Jolt");
                const char* jTypes[] = {"Fija (Fixed)", "Punto (Point)", "Bisagra (Hinge)", "Pistón (Slider)", "Distancia", "Cono"};
                int jt = static_cast<int>(selectedObject->physicsJoint.type);
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::Combo("Tipo Unión", &jt, jTypes, 6)) {
                    selectedObject->physicsJoint.type = static_cast<PhysicsJointType>(jt);
                    selectedObject->pegoPreset = PegoPreset::Custom;
                    actions.physicsRebuildRequested = true;
                }

                std::string targetPreview = "Mundo (Ancla Fija)";
                for (const auto& cand : scene.objects) {
                    if (cand.id == selectedObject->physicsJoint.connectedObjectId && cand.id != selectedObject->id) {
                        targetPreview = cand.name;
                        break;
                    }
                }
                ImGui::SetNextItemWidth(160.0f);
                if (ImGui::BeginCombo("Conectar a", targetPreview.c_str())) {
                    if (ImGui::Selectable("Mundo (Ancla Fija)", selectedObject->physicsJoint.connectedObjectId == 0)) {
                        selectedObject->physicsJoint.connectedObjectId = 0;
                        actions.physicsRebuildRequested = true;
                    }
                    for (const auto& cand : scene.objects) {
                        if (cand.id == selectedObject->id || !cand.physicsEnabled) continue;
                        if (ImGui::Selectable(cand.name.c_str(), selectedObject->physicsJoint.connectedObjectId == cand.id)) {
                            selectedObject->physicsJoint.connectedObjectId = cand.id;
                            actions.physicsRebuildRequested = true;
                        }
                    }
                    ImGui::EndCombo();
                }

                const char* axes[] = {"Eje X", "Eje Y", "Eje Z"};
                ImGui::SetNextItemWidth(120.0f);
                if (ImGui::Combo("Eje", &selectedObject->physicsJoint.axisIndex, axes, 3)) {
                    actions.physicsRebuildRequested = true;
                }
                if (ImGui::Checkbox("Límites", &selectedObject->physicsJoint.useLimits)) {
                    actions.physicsRebuildRequested = true;
                }
                if (selectedObject->physicsJoint.useLimits) {
                    ImGui::SetNextItemWidth(90.0f);
                    if (ImGui::DragFloat("Min", &selectedObject->physicsJoint.limitMin, 0.05f, -3.14f, 10.0f, "%.2f")) {
                        actions.physicsRebuildRequested = true;
                    }
                    ImGui::SetNextItemWidth(90.0f);
                    if (ImGui::DragFloat("Max", &selectedObject->physicsJoint.limitMax, 0.05f, -3.14f, 20.0f, "%.2f")) {
                        actions.physicsRebuildRequested = true;
                    }
                }

                if (selectedObject->physicsJoint.type == PhysicsJointType::Hinge ||
                    selectedObject->physicsJoint.type == PhysicsJointType::Slider) {
                    const char* mModes[] = {"Apagado", "Velocidad", "Posición"};
                    int mm = static_cast<int>(selectedObject->physicsJoint.motorMode);
                    ImGui::SetNextItemWidth(140.0f);
                    if (ImGui::Combo("Motor", &mm, mModes, 3)) {
                        selectedObject->physicsJoint.motorMode = static_cast<JointMotorMode>(mm);
                        selectedObject->pegoPreset = PegoPreset::Custom;
                        actions.physicsRebuildRequested = true;
                    }
                    if (selectedObject->physicsJoint.motorMode != JointMotorMode::Off) {
                        ImGui::SetNextItemWidth(120.0f);
                        if (ImGui::DragFloat("Objetivo", &selectedObject->physicsJoint.motorTarget, 0.1f, -30.0f, 30.0f, "%.2f")) {
                            actions.physicsRebuildRequested = true;
                        }
                        ImGui::SetNextItemWidth(120.0f);
                        if (ImGui::DragFloat("Fuerza Max", &selectedObject->physicsJoint.motorMaxForce, 5.0f, 1.0f, 5000.0f, "%.0f N")) {
                            actions.physicsRebuildRequested = true;
                        }
                        hint("Impulsa la unión hasta la velocidad o ángulo/posición objetivo.");
                    }
                }
            }
        }
    }
    ImGui::EndTabItem();
}

} // namespace oge
