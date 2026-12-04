// Per-object drawing: meshes, multi-slot materials, BOGE chunks, instancing, culling and editor gizmos.
// Moved verbatim from src/render/renderer.cpp during the Step 3 reorganisation (no behaviour change).

#include "render/renderer.hpp"

#include "animation/scene_evaluator.hpp"
#include "environment/env_systems.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <vector>
#include "render/renderer_internal.hpp"

namespace oge {

using namespace render_detail;

void Renderer::DrawSceneObjectGeometry(
    const Shader& shader,
    const glm::mat4& viewProj,
    const SceneObject& obj,
    float outlinePaddingMeters,
    GLuint bakedVbo
) {
    const glm::mat4 baseTransform =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    shader.SetMat4("uViewProj", viewProj);

    auto drawMesh = [&](const MeshBuffer& mesh, const glm::mat4& model) {
        shader.SetMat4("uModel", model);
        glBindVertexArray(mesh.vao);
        if (bakedVbo != 0) {
            glBindBuffer(GL_ARRAY_BUFFER, bakedVbo);
            glEnableVertexAttribArray(6);
            glVertexAttribPointer(6, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        }
        glDrawArrays(GL_TRIANGLES, 0, mesh.vertexCount);
        if (bakedVbo != 0) {
            glDisableVertexAttribArray(6);
        }
    };

    if (!obj.softBodyDeformedVertices.empty()) {
        if (deformedSoftMesh_.vao == 0) {
            glGenVertexArrays(1, &deformedSoftMesh_.vao);
            glGenBuffers(1, &deformedSoftMesh_.vbo);
            glBindVertexArray(deformedSoftMesh_.vao);
            glBindBuffer(GL_ARRAY_BUFFER, deformedSoftMesh_.vbo);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(3 * sizeof(float)));
        } else {
            glBindVertexArray(deformedSoftMesh_.vao);
            glBindBuffer(GL_ARRAY_BUFFER, deformedSoftMesh_.vbo);
        }
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(obj.softBodyDeformedVertices.size() * sizeof(MeshVertex)),
            obj.softBodyDeformedVertices.data(),
            GL_DYNAMIC_DRAW
        );
        deformedSoftMesh_.vertexCount = static_cast<GLsizei>(obj.softBodyDeformedVertices.size());
        const float padScale = outlinePaddingMeters > 0.0f ? 1.035f : 1.0f;
        const glm::mat4 sbModel =
            glm::translate(glm::mat4(1.0f), obj.position) *
            glm::scale(glm::mat4(1.0f), glm::vec3(padScale));
        drawMesh(deformedSoftMesh_, sbModel);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindVertexArray(0);
        return;
    }

    switch (obj.shape) {
    case ShapeType::Box:
    case ShapeType::GodRay: {
        const glm::vec3 scale = obj.halfExtents + glm::vec3(outlinePaddingMeters);
        drawMesh(unitBox_, glm::scale(baseTransform, scale));
        break;
    }
    case ShapeType::Trigger: {
        if (obj.meshAssetId != 0) {
            auto it = dynamicMeshes_.find(obj.meshAssetId);
            if (it != dynamicMeshes_.end() && it->second.vertexCount > 0) {
                const float padScale = outlinePaddingMeters > 0.0f ? 1.035f : 1.0f;
                drawMesh(it->second, glm::scale(baseTransform, glm::vec3(padScale)));
                break;
            }
        }
        const glm::vec3 scale = obj.halfExtents + glm::vec3(outlinePaddingMeters);
        drawMesh(unitBox_, glm::scale(baseTransform, scale));
        break;
    }
    case ShapeType::Sphere: {
        const float r = obj.halfExtents.x + outlinePaddingMeters;
        drawMesh(unitSphere_, glm::scale(baseTransform, glm::vec3(r)));
        break;
    }
    case ShapeType::Cylinder: {
        const float r = obj.halfExtents.x + outlinePaddingMeters;
        const float hh = obj.halfExtents.z + outlinePaddingMeters;
        drawMesh(unitCylinder_, glm::scale(baseTransform, glm::vec3(r, r, hh)));
        break;
    }
    case ShapeType::Capsule: {
        const float r = obj.halfExtents.x + outlinePaddingMeters;
        const float hh = obj.halfExtents.z;
        drawMesh(unitBarrel_, glm::scale(baseTransform, glm::vec3(r, r, hh)));
        const glm::mat4 topCap = glm::scale(glm::translate(baseTransform, glm::vec3(0.0f, 0.0f, hh)), glm::vec3(r));
        drawMesh(unitHemisphere_, topCap);
        const glm::mat4 flipX = glm::rotate(glm::mat4(1.0f), kPi, glm::vec3(1.0f, 0.0f, 0.0f));
        const glm::mat4 botCap = glm::scale(glm::translate(baseTransform, glm::vec3(0.0f, 0.0f, -hh)) * flipX, glm::vec3(r));
        drawMesh(unitHemisphere_, botCap);
        break;
    }
    case ShapeType::Mesh: {
        uint32_t assetId = obj.meshAssetId;
        if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
            assetId = mf->meshAssetId;
        }
        auto it = dynamicMeshes_.find(assetId);
        if (it != dynamicMeshes_.end() && it->second.vertexCount > 0) {
            const float padScale = outlinePaddingMeters > 0.0f ? 1.035f : 1.0f;
            drawMesh(it->second, glm::scale(baseTransform, glm::vec3(padScale)));
        }
        break;
    }
    case ShapeType::Light: {
        const float r = 0.16f + outlinePaddingMeters;
        drawMesh(unitSphere_, glm::scale(baseTransform, glm::vec3(r)));
        break;
    }
    case ShapeType::Audio: {
        const float r = 0.22f + outlinePaddingMeters;
        drawMesh(unitSphere_, glm::scale(baseTransform, glm::vec3(r)));
        break;
    }
    case ShapeType::Character:
    case ShapeType::Npc: {
        const float padScale = outlinePaddingMeters > 0.0f ? 1.03f : 1.0f;
        const glm::mat4 cModel = glm::scale(baseTransform, glm::vec3(padScale));
        if (!obj.skinnedCharacterVertices.empty()) {
            if (deformedCharMesh_.vao == 0) {
                glGenVertexArrays(1, &deformedCharMesh_.vao);
                glGenBuffers(1, &deformedCharMesh_.vbo);
                glBindVertexArray(deformedCharMesh_.vao);
                glBindBuffer(GL_ARRAY_BUFFER, deformedCharMesh_.vbo);
                glEnableVertexAttribArray(0);
                glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(0));
                glEnableVertexAttribArray(1);
                glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(3 * sizeof(float)));
                glEnableVertexAttribArray(5);
                glVertexAttribPointer(5, 3, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(6 * sizeof(float)));
                glEnableVertexAttribArray(7);
                glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, sizeof(SkinnedRenderVertex), reinterpret_cast<void*>(9 * sizeof(float)));
            } else {
                glBindVertexArray(deformedCharMesh_.vao);
                glBindBuffer(GL_ARRAY_BUFFER, deformedCharMesh_.vbo);
            }
            glBufferData(
                GL_ARRAY_BUFFER,
                static_cast<GLsizeiptr>(obj.skinnedCharacterVertices.size() * sizeof(SkinnedRenderVertex)),
                obj.skinnedCharacterVertices.data(),
                GL_DYNAMIC_DRAW
            );
            deformedCharMesh_.vertexCount = static_cast<GLsizei>(obj.skinnedCharacterVertices.size());
            drawMesh(deformedCharMesh_, cModel);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        } else {
            auto cit = characterRestMeshes_.find(obj.characterAssetId);
            if (cit != characterRestMeshes_.end() && cit->second.vertexCount > 0) {
                drawMesh(cit->second, cModel);
            } else {
                drawMesh(unitBox_, glm::scale(glm::translate(cModel, glm::vec3(0.0f, 0.0f, 0.9f)), glm::vec3(0.32f, 0.25f, 0.9f)));
            }
        }
        break;
    }
    case ShapeType::Curve:
    case ShapeType::Empty:
        break;
    }

    glBindVertexArray(0);
}

const Renderer::MultiSlotMeshBuffer* Renderer::EnsureMultiSlotMesh(const Scene& scene, const SceneObject& obj) {
    uint32_t effectiveAssetId = obj.meshAssetId;
    if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
        effectiveAssetId = mf->meshAssetId;
    }

    auto existing = multiSlotMeshes_.find(obj.id);
    if (existing != multiSlotMeshes_.end()) {
        const MultiSlotMeshBuffer& buf = existing->second;
        if (buf.builtRevision == obj.faceSlotsRevision &&
            buf.builtMeshAssetId == effectiveAssetId &&
            buf.builtShape == obj.shape &&
            glm::all(glm::lessThan(glm::abs(buf.builtHalfExtents - obj.halfExtents), glm::vec3(1e-4f)))) {
            return &buf;
        }
    }

    std::vector<MeshVertex> tris;
    BuildObjectLocalTriangles(scene, obj, tris);
    if (tris.size() < 3) {
        return nullptr;
    }

    const size_t triCount = tris.size() / 3;
    std::vector<uint32_t> bucketIndices[9];
    for (size_t t = 0; t < triCount; ++t) {
        uint8_t s = (t < obj.faceMaterialSlots.size()) ? obj.faceMaterialSlots[t] : 0;
        if (s >= 9) s = 0;
        const uint32_t base = static_cast<uint32_t>(t * 3);
        bucketIndices[s].push_back(base + 0);
        bucketIndices[s].push_back(base + 1);
        bucketIndices[s].push_back(base + 2);
    }

    MultiSlotMeshBuffer& buf = multiSlotMeshes_[obj.id];
    if (buf.vao == 0) {
        glGenVertexArrays(1, &buf.vao);
        glGenBuffers(1, &buf.vbo);
        glGenBuffers(1, &buf.ebo);
    }

    std::vector<uint32_t> packedIndices;
    packedIndices.reserve(tris.size());
    buf.ranges.clear();
    for (uint8_t s = 0; s < 9; ++s) {
        if (bucketIndices[s].empty()) continue;
        MultiSlotRange r{};
        r.slotIdx = s;
        r.indexOffsetBytes = packedIndices.size() * sizeof(uint32_t);
        r.indexCount = static_cast<GLsizei>(bucketIndices[s].size());
        packedIndices.insert(packedIndices.end(), bucketIndices[s].begin(), bucketIndices[s].end());
        buf.ranges.push_back(r);
    }

    glBindVertexArray(buf.vao);
    glBindBuffer(GL_ARRAY_BUFFER, buf.vbo);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(tris.size() * sizeof(MeshVertex)),
        tris.data(),
        GL_STATIC_DRAW
    );
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf.ebo);
    glBufferData(
        GL_ELEMENT_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(packedIndices.size() * sizeof(uint32_t)),
        packedIndices.data(),
        GL_STATIC_DRAW
    );
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    const MeshAsset* uvAsset = (obj.shape == ShapeType::Mesh) ? scene.FindMeshAsset(effectiveAssetId) : nullptr;
    if (uvAsset != nullptr && uvAsset->uvs.size() == tris.size()) {
        if (buf.uvVbo == 0) glGenBuffers(1, &buf.uvVbo);
        glBindBuffer(GL_ARRAY_BUFFER, buf.uvVbo);
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(uvAsset->uvs.size() * sizeof(glm::vec2)),
            uvAsset->uvs.data(),
            GL_STATIC_DRAW
        );
        glEnableVertexAttribArray(7);
        glVertexAttribPointer(7, 2, GL_FLOAT, GL_FALSE, sizeof(glm::vec2), nullptr);
    } else {
        glDisableVertexAttribArray(7);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    buf.builtRevision = obj.faceSlotsRevision;
    buf.builtMeshAssetId = effectiveAssetId;
    buf.builtShape = obj.shape;
    buf.builtHalfExtents = obj.halfExtents;
    return &buf;
}

void Renderer::DrawMaterialAssignerOverlay(
    const glm::mat4& viewProj,
    const Scene& scene,
    const SceneObject& obj,
    const TransformGuideOverlay& guide
) {
    std::vector<MeshVertex> tris;
    BuildObjectLocalTriangles(scene, obj, tris);
    if (tris.size() < 3) return;

    if (assignOverlayVao_ == 0) {
        glGenVertexArrays(1, &assignOverlayVao_);
        glGenBuffers(1, &assignOverlayVbo_);
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), nullptr);
        glBindVertexArray(0);
    }

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    const size_t triCount = tris.size() / 3;
    std::vector<glm::vec3> selVerts;
    std::vector<glm::vec3> hoverVerts;
    std::vector<glm::vec3> slotRimVerts;
    selVerts.reserve(256);

    for (size_t t = 0; t < triCount; ++t) {
        const glm::vec3& p0 = tris[t * 3 + 0].position;
        const glm::vec3& p1 = tris[t * 3 + 1].position;
        const glm::vec3& p2 = tris[t * 3 + 2].position;
        const bool isSel = (t < guide.materialAssignSelectedFaces.size() && guide.materialAssignSelectedFaces[t] != 0);
        const bool isHov = (guide.materialAssignHoverFace >= 0 && static_cast<size_t>(guide.materialAssignHoverFace) == t);
        if (isSel) {
            selVerts.push_back(p0);
            selVerts.push_back(p1);
            selVerts.push_back(p2);
        } else if (isHov) {
            hoverVerts.push_back(p0);
            hoverVerts.push_back(p1);
            hoverVerts.push_back(p2);
        } else if (t < obj.faceMaterialSlots.size() && obj.faceMaterialSlots[t] > 0) {
            // Subtle slot tint indicator on assigned faces
            slotRimVerts.push_back(p0);
            slotRimVerts.push_back(p1);
            slotRimVerts.push_back(p1);
            slotRimVerts.push_back(p2);
            slotRimVerts.push_back(p2);
            slotRimVerts.push_back(p0);
        }
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    // 1) Crisp subtle wireframe edges across the isolated object
    glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
    glEnable(GL_POLYGON_OFFSET_LINE);
    glPolygonOffset(-1.2f, -1.2f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", glm::vec4(0.78f, 0.88f, 1.0f, 0.28f));
    DrawSceneObjectGeometry(lineShader_, viewProj, obj, 0.0f, 0);
    glDisable(GL_POLYGON_OFFSET_LINE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    // 2) Hover face highlight (before selection so orange selected wins on top)
    if (!hoverVerts.empty()) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-2.0f, -2.0f);
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(0.32f, 0.88f, 1.0f, 0.30f));
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(hoverVerts.size() * sizeof(glm::vec3)), hoverVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(hoverVerts.size()));
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    // 3) Selected faces highlight (Blender orange)
    if (!selVerts.empty()) {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(-2.4f, -2.4f);
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(1.0f, 0.56f, 0.14f, 0.44f));
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(selVerts.size() * sizeof(glm::vec3)), selVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(selVerts.size()));
        glDisable(GL_POLYGON_OFFSET_FILL);
    }

    // 4) Non-zero slot wireframe accent so assigned multi-material boundaries are visible in Q mode
    if (!slotRimVerts.empty()) {
        lineShader_.Bind();
        lineShader_.SetMat4("uViewProj", viewProj);
        lineShader_.SetMat4("uModel", model);
        lineShader_.SetVec4("uColor", glm::vec4(0.42f, 0.96f, 0.58f, 0.52f));
        glBindVertexArray(assignOverlayVao_);
        glBindBuffer(GL_ARRAY_BUFFER, assignOverlayVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(slotRimVerts.size() * sizeof(glm::vec3)), slotRimVerts.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_LINES, 0, static_cast<GLsizei>(slotRimVerts.size()));
    }

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glDepthMask(GL_TRUE);
}

void Renderer::DrawBogeChunks(
    const Shader& shader,
    const glm::mat4& viewProj,
    const SceneObject& obj,
    const glm::vec3& exteriorColor,
    const FrustumPlanes* cullingFrustum,
    float cullingMarginMeters
) {
    if (obj.boge.renderChunks.empty()) return;

    std::vector<MeshVertex> solidExtVerts;
    std::vector<MeshVertex> solidIntVerts;
    struct FadingChunkBatch {
        float opacity = 1.0f;
        std::vector<MeshVertex> extVerts;
        std::vector<MeshVertex> intVerts;
    };
    std::vector<FadingChunkBatch> fadingBatches;

    for (const auto& rc : obj.boge.renderChunks) {
        if (rc.vertices.size() < 3 || rc.opacity <= 0.005f) continue;
        if (cullingFrustum) {
            const glm::vec3 cw = glm::vec3(rc.worldTransform * glm::vec4(rc.centroid, 1.0f));
            if (!IsSphereInFrustum(*cullingFrustum, cw, std::max(rc.boundRadius, 1.25f) + cullingMarginMeters)) {
                continue;
            }
        }
        const glm::mat3 nMat = glm::transpose(glm::inverse(glm::mat3(rc.worldTransform)));
        const size_t triCount = rc.vertices.size() / 3;
        const bool isFading = (rc.opacity < 0.995f);
        if (isFading) {
            fadingBatches.emplace_back();
            fadingBatches.back().opacity = rc.opacity;
        }
        auto& extDst = isFading ? fadingBatches.back().extVerts : solidExtVerts;
        auto& intDst = isFading ? fadingBatches.back().intVerts : solidIntVerts;

        for (size_t t = 0; t < triCount; ++t) {
            const bool isInt = (t < rc.isInteriorTri.size() && rc.isInteriorTri[t] != 0);
            auto& dst = isInt ? intDst : extDst;
            for (int k = 0; k < 3; ++k) {
                const MeshVertex& sv = rc.vertices[t * 3 + k];
                MeshVertex wv;
                wv.position = glm::vec3(rc.worldTransform * glm::vec4(sv.position, 1.0f));
                wv.normal = glm::normalize(nMat * sv.normal);
                if (!std::isfinite(wv.normal.x)) wv.normal = glm::vec3(0.0f, 0.0f, 1.0f);
                dst.push_back(wv);
            }
        }
    }

    if (solidExtVerts.empty() && solidIntVerts.empty() && fadingBatches.empty()) return;

    if (bogeChunkMesh_.vao == 0) {
        glGenVertexArrays(1, &bogeChunkMesh_.vao);
        glGenBuffers(1, &bogeChunkMesh_.vbo);
        glBindVertexArray(bogeChunkMesh_.vao);
        glBindBuffer(GL_ARRAY_BUFFER, bogeChunkMesh_.vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(MeshVertex), reinterpret_cast<void*>(3 * sizeof(float)));
    } else {
        glBindVertexArray(bogeChunkMesh_.vao);
        glBindBuffer(GL_ARRAY_BUFFER, bogeChunkMesh_.vbo);
    }

    shader.SetMat4("uViewProj", viewProj);
    shader.SetMat4("uModel", glm::mat4(1.0f));

    if (!solidExtVerts.empty() || !solidIntVerts.empty()) {
        shader.SetFloat("uAlpha", 1.0f);
        shader.SetInt("uAlphaMode", 0);
        if (!solidExtVerts.empty()) {
            shader.SetVec3("uBaseColor", exteriorColor);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solidExtVerts.size() * sizeof(MeshVertex)), solidExtVerts.data(), GL_DYNAMIC_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(solidExtVerts.size()));
        }
        if (!solidIntVerts.empty()) {
            shader.SetVec3("uBaseColor", obj.boge.interiorColor);
            glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(solidIntVerts.size() * sizeof(MeshVertex)), solidIntVerts.data(), GL_DYNAMIC_DRAW);
            glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(solidIntVerts.size()));
        }
    }

    if (!fadingBatches.empty()) {
        // Depth-prepass + GL_LEQUAL alpha blend ensures overlapping interior fracture faces fade organically without bleed-through
        for (const auto& fb : fadingBatches) {
            shader.SetFloat("uAlpha", fb.opacity);
            shader.SetInt("uAlphaMode", 2);

            glDisable(GL_BLEND);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDepthMask(GL_TRUE);
            glDepthFunc(GL_LESS);
            if (!fb.extVerts.empty()) {
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.extVerts.size() * sizeof(MeshVertex)), fb.extVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.extVerts.size()));
            }
            if (!fb.intVerts.empty()) {
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.intVerts.size() * sizeof(MeshVertex)), fb.intVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.intVerts.size()));
            }

            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glDepthMask(GL_FALSE);
            glDepthFunc(GL_LEQUAL);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            if (!fb.extVerts.empty()) {
                shader.SetVec3("uBaseColor", exteriorColor);
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.extVerts.size() * sizeof(MeshVertex)), fb.extVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.extVerts.size()));
            }
            if (!fb.intVerts.empty()) {
                shader.SetVec3("uBaseColor", obj.boge.interiorColor);
                glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(fb.intVerts.size() * sizeof(MeshVertex)), fb.intVerts.data(), GL_DYNAMIC_DRAW);
                glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(fb.intVerts.size()));
            }
        }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthFunc(GL_LESS);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        shader.SetFloat("uAlpha", 1.0f);
        shader.SetInt("uAlphaMode", 0);
    }

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

FrustumPlanes Renderer::ExtractFrustumPlanes(const glm::mat4& vp) {
    // GLM is column-major: vp[col][row]
    const glm::vec4 row0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    const glm::vec4 row1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    const glm::vec4 row2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    const glm::vec4 row3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

    FrustumPlanes fp;
    fp.planes[0] = row3 + row0; // Left
    fp.planes[1] = row3 - row0; // Right
    fp.planes[2] = row3 + row1; // Bottom
    fp.planes[3] = row3 - row1; // Top
    fp.planes[4] = row3 + row2; // Near
    fp.planes[5] = row3 - row2; // Far

    for (auto& p : fp.planes) {
        const float len = glm::length(glm::vec3(p));
        if (len > 1e-6f) {
            p /= len;
        }
    }
    return fp;
}

bool Renderer::IsSphereInFrustum(const FrustumPlanes& frustum, const glm::vec3& worldCenter, float radiusWithMargin) {
    for (const auto& p : frustum.planes) {
        const float dist = p.x * worldCenter.x + p.y * worldCenter.y + p.z * worldCenter.z + p.w;
        if (dist < -radiusWithMargin) {
            return false;
        }
    }
    return true;
}

void Renderer::ComputeObjectWorldBounds(const Scene& scene, const SceneObject& obj, glm::vec3& outCenter, float& outRadius) {
    const glm::vec3 absScale = glm::abs(obj.scale);
    if (obj.boge.enabled && obj.boge.runtimeFractured && !obj.boge.renderChunks.empty()) {
        glm::vec3 bMin(1e9f), bMax(-1e9f);
        for (const auto& rc : obj.boge.renderChunks) {
            for (const auto& v : rc.vertices) {
                const glm::vec3 wp = glm::vec3(rc.worldTransform * glm::vec4(v.position, 1.0f));
                bMin = glm::min(bMin, wp);
                bMax = glm::max(bMax, wp);
            }
        }
        if (bMin.x <= bMax.x) {
            outCenter = (bMin + bMax) * 0.5f;
            outRadius = std::max(glm::length((bMax - bMin) * 0.5f), 0.5f);
            return;
        }
    }

    switch (obj.shape) {
    case ShapeType::Box:
    case ShapeType::Trigger:
        outCenter = obj.position;
        outRadius = glm::length(glm::abs(obj.halfExtents) * absScale);
        return;
    case ShapeType::Sphere:
        outCenter = obj.position;
        outRadius = std::abs(obj.halfExtents.x) * std::max({absScale.x, absScale.y, absScale.z});
        return;
    case ShapeType::Capsule:
    case ShapeType::Cylinder: {
        const float r = std::abs(obj.halfExtents.x) * std::max(absScale.x, absScale.y);
        const float hh = std::abs(obj.halfExtents.z) * absScale.z;
        outCenter = obj.position;
        outRadius = std::sqrt(r * r + (hh + r) * (hh + r));
        return;
    }
    case ShapeType::Mesh: {
        if (!obj.softBodyDeformedVertices.empty()) {
            glm::vec3 bMin(1e9f), bMax(-1e9f);
            for (const auto& v : obj.softBodyDeformedVertices) {
                bMin = glm::min(bMin, v.position);
                bMax = glm::max(bMax, v.position);
            }
            const glm::vec3 localC = (bMin + bMax) * 0.5f;
            outCenter = obj.position + localC;
            outRadius = glm::length((bMax - bMin) * 0.5f);
            return;
        }
        uint32_t assetId = obj.meshAssetId;
        if (const MeshFrame* mf = obj.FindMeshFrame(obj.evaluatedFrame)) {
            assetId = mf->meshAssetId;
        }
        if (const MeshAsset* asset = scene.FindMeshAsset(assetId)) {
            const glm::vec3 localC = (asset->boundsMin + asset->boundsMax) * 0.5f * obj.scale;
            const glm::vec3 localH = (asset->boundsMax - asset->boundsMin) * 0.5f * absScale;
            outCenter = obj.position + obj.rotation * localC;
            outRadius = glm::length(localH);
            return;
        }
        break;
    }
    case ShapeType::Character:
    case ShapeType::Npc:
        outCenter = obj.position + glm::vec3(0.0f, 0.0f, 1.0f);
        outRadius = 2.0f;
        return;
    case ShapeType::GodRay:
        outCenter = obj.position;
        outRadius = glm::length(obj.halfExtents * glm::max(absScale, glm::vec3(0.05f)));
        return;
    default:
        break;
    }
    outCenter = obj.position;
    outRadius = 2.0f;
}

void Renderer::DrawInstancedMesh(
    const Shader& shader,
    const glm::mat4& viewProj,
    const Scene& scene,
    const SceneObject& obj,
    const InstanceFrame& frame,
    float outlineScaleFactor,
    const FrustumPlanes* cullingFrustum,
    float cullingMarginMeters
) {
    if (frame.transforms.empty()) return;
    auto it = dynamicMeshes_.find(frame.prototypeAssetId);
    if (it == dynamicMeshes_.end() || it->second.vertexCount == 0) return;

    const glm::mat4 baseTransform =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    const std::vector<glm::mat4>* matsToDraw = &frame.transforms;
    if (cullingFrustum != nullptr) {
        glm::vec3 protoCenter(0.0f);
        float protoRadius = 1.0f;
        if (const MeshAsset* protoAsset = scene.FindMeshAsset(frame.prototypeAssetId)) {
            protoCenter = (protoAsset->boundsMin + protoAsset->boundsMax) * 0.5f;
            protoRadius = glm::length((protoAsset->boundsMax - protoAsset->boundsMin) * 0.5f);
        }

        visibleInstancesScratch_.clear();
        visibleInstancesScratch_.reserve(frame.transforms.size());
        for (const glm::mat4& rawMat : frame.transforms) {
            const glm::mat4 worldMat = baseTransform * rawMat;
            const glm::vec3 worldCenter = glm::vec3(worldMat * glm::vec4(protoCenter, 1.0f));
            const float sx = glm::length(glm::vec3(worldMat[0]));
            const float sy = glm::length(glm::vec3(worldMat[1]));
            const float sz = glm::length(glm::vec3(worldMat[2]));
            const float maxScale = std::max({sx, sy, sz, 0.01f});
            const float effRadius = protoRadius * maxScale + cullingMarginMeters;
            if (IsSphereInFrustum(*cullingFrustum, worldCenter, effRadius)) {
                visibleInstancesScratch_.push_back(rawMat);
            } else {
                ++lastCulledCount_;
            }
        }
        if (visibleInstancesScratch_.empty()) {
            return;
        }
        lastDrawnCount_ += static_cast<int>(visibleInstancesScratch_.size());
        matsToDraw = &visibleInstancesScratch_;
    } else {
        lastDrawnCount_ += static_cast<int>(frame.transforms.size());
    }

    shader.SetMat4("uViewProj", viewProj);
    shader.SetMat4("uModel", baseTransform);
    shader.SetFloat("uLocalScale", outlineScaleFactor);

    glBindVertexArray(it->second.vao);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(matsToDraw->size() * sizeof(glm::mat4)),
        matsToDraw->data(),
        GL_DYNAMIC_DRAW
    );

    for (GLuint col = 0; col < 4; ++col) {
        const GLuint loc = 2 + col;
        glEnableVertexAttribArray(loc);
        glVertexAttribPointer(
            loc, 4, GL_FLOAT, GL_FALSE, sizeof(glm::mat4),
            reinterpret_cast<void*>(static_cast<size_t>(col) * sizeof(glm::vec4))
        );
        glVertexAttribDivisor(loc, 1);
    }

    glDrawArraysInstanced(GL_TRIANGLES, 0, it->second.vertexCount, static_cast<GLsizei>(matsToDraw->size()));

    for (GLuint col = 0; col < 4; ++col) {
        const GLuint loc = 2 + col;
        glVertexAttribDivisor(loc, 0);
        glDisableVertexAttribArray(loc);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void Renderer::DrawCurveObject(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    auto it = dynamicCurves_.find(obj.meshAssetId);
    if (it == dynamicCurves_.end() || it->second.vertexCount == 0) return;

    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale);

    glLineWidth(selected ? 3.0f : 2.0f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", selected ? glm::vec4(1.0f, 0.62f, 0.20f, 1.0f) : glm::vec4(0.95f, 0.78f, 0.35f, 0.95f));

    glBindVertexArray(it->second.vao);
    glDrawArrays(GL_LINES, 0, it->second.vertexCount);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawLightGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation);

    glLineWidth(selected ? 2.4f : 1.5f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    const glm::vec4 col = selected
        ? glm::vec4(1.0f, 0.70f, 0.24f, 0.95f)
        : glm::vec4(obj.light.color, 0.78f);
    lineShader_.SetVec4("uColor", col);

    glBindVertexArray(lightGizmoVao_);
    // Point light draws only the ring; directional lights draw shaft+arrow+ring
    const GLsizei first = (obj.light.type == LightType::Point) ? 10 : 0;
    glDrawArrays(GL_LINES, first, lightGizmoVertexCount_ - first);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawTriggerVolume(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale * obj.halfExtents);

    const bool activeOverlap = (obj.trigger.activeOverlapCount > 0);
    glm::vec3 idleCol(0.24f, 0.92f, 0.56f);
    if (obj.trigger.action == TriggerActionType::WaterSwimVolume) {
        idleCol = glm::vec3(0.16f, 0.78f, 0.98f);
    } else if (obj.trigger.action == TriggerActionType::WallTouchIK) {
        idleCol = glm::vec3(0.76f, 0.42f, 1.0f);
    } else if (obj.trigger.action == TriggerActionType::InteractCharacter) {
        idleCol = glm::vec3(0.98f, 0.84f, 0.25f);
    }
    const glm::vec3 wireRgb = selected
        ? glm::vec3(1.0f, 0.70f, 0.22f)
        : (activeOverlap ? glm::vec3(0.95f, 0.85f, 0.22f) : idleCol);

    // Faint translucent tint inside the trigger volume
    glDepthMask(GL_FALSE);
    outlineShader_.Bind();
    outlineShader_.SetVec4("uColor", glm::vec4(wireRgb, activeOverlap ? 0.22f : 0.10f));
    DrawSceneObjectGeometry(outlineShader_, viewProj, obj, 0.0f, 0);
    glDepthMask(GL_TRUE);

    // Crisp wireframe outline (copies proxy mesh geometry when meshAssetId != 0, else box)
    glLineWidth(selected ? 2.8f : 1.8f);
    if (obj.meshAssetId != 0) {
        auto it = dynamicMeshes_.find(obj.meshAssetId);
        if (it != dynamicMeshes_.end() && it->second.vertexCount > 0) {
            glPolygonMode(GL_FRONT_AND_BACK, GL_LINE);
            lineShader_.Bind();
            lineShader_.SetVec4("uColor", glm::vec4(wireRgb, 0.95f));
            DrawSceneObjectGeometry(lineShader_, viewProj, obj, 0.0f, 0);
            glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
            glLineWidth(1.0f);
            return;
        }
    }
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", glm::vec4(wireRgb, 0.95f));
    glBindVertexArray(wireBoxVao_);
    glDrawArrays(GL_LINES, 0, 24);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

void Renderer::DrawGodRayGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(obj.rotation) *
        glm::scale(glm::mat4(1.0f), obj.scale * obj.halfExtents);
    const glm::vec3 col = selected ? glm::vec3(1.0f, 0.72f, 0.22f) : glm::min(obj.godRay.color * 0.95f + glm::vec3(0.12f), glm::vec3(1.0f));
    glLineWidth(selected ? 2.6f : 1.5f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetMat4("uModel", model);
    lineShader_.SetVec4("uColor", glm::vec4(col, selected ? 0.95f : 0.68f));
    glBindVertexArray(wireBoxVao_);
    glDrawArrays(GL_LINES, 0, 24);
    glBindVertexArray(0);
    glLineWidth(1.0f);
}



void Renderer::DestroyGodRayDepth() {
    if (godRayDepthFbo_) { glDeleteFramebuffers(1, &godRayDepthFbo_); godRayDepthFbo_ = 0; }
    if (godRayDepthTex_) { glDeleteTextures(1, &godRayDepthTex_); godRayDepthTex_ = 0; }
    godRayDepthW_ = 0;
    godRayDepthH_ = 0;
}

bool Renderer::CaptureSceneDepthForGodRays() {
    GLint srcFbo = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &srcFbo);
    const int kind = (srcFbo == 0) ? 0 : 1;
    if (godRayDepthBlitFailed_[kind]) return false;
    GLint vp[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0) return false;

    if (godRayDepthFbo_ == 0 || godRayDepthW_ != vp[2] || godRayDepthH_ != vp[3]) {
        DestroyGodRayDepth();
        godRayDepthW_ = vp[2];
        godRayDepthH_ = vp[3];
        glGenTextures(1, &godRayDepthTex_);
        glBindTexture(GL_TEXTURE_2D, godRayDepthTex_);
        // Same packed format as the scene depth buffers, so the blit is a plain copy
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, vp[2], vp[3], 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &godRayDepthFbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, godRayDepthFbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, godRayDepthTex_, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        const bool complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(srcFbo));
        if (!complete) {
            DestroyGodRayDepth();
            godRayDepthBlitFailed_[0] = godRayDepthBlitFailed_[1] = true;
            return false;
        }
    }

    while (glGetError() != GL_NO_ERROR) {}
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(srcFbo));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, godRayDepthFbo_);
    glBlitFramebuffer(vp[0], vp[1], vp[0] + vp[2], vp[1] + vp[3], 0, 0, vp[2], vp[3], GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    const bool ok = (glGetError() == GL_NO_ERROR);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(srcFbo));
    if (!ok) {
        // This driver cannot copy that depth buffer: fall back to the depth test (once, no retries)
        godRayDepthBlitFailed_[kind] = true;
    }
    return ok;
}

void Renderer::DrawGodRayVolume(
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    bool ogreMode,
    const Scene& scene,
    const SceneObject& obj,
    float elapsedSeconds,
    bool hasSceneDepth,
    const glm::vec4& viewportRect
) {
    if (unitBox_.vertexCount <= 0 || obj.godRay.intensity <= 0.005f) return;

    const glm::vec3 worldHalf = glm::max(obj.halfExtents * glm::abs(obj.scale), glm::vec3(0.15f));
    const glm::quat rot = glm::normalize(obj.rotation);
    const glm::mat4 model =
        glm::translate(glm::mat4(1.0f), obj.position) *
        glm::mat4_cast(rot) *
        glm::scale(glm::mat4(1.0f), worldHalf);
    const glm::mat4 invModel = glm::inverse(model);

    // Direction toward the light (world space)
    const float pitchR = glm::radians(std::clamp(obj.godRay.beamPitchDeg, 5.0f, 89.0f));
    const float yawR = glm::radians(obj.godRay.beamYawDeg);
    glm::vec3 lightOriginDirWorld(
        std::cos(pitchR) * std::cos(yawR),
        std::cos(pitchR) * std::sin(yawR),
        std::sin(pitchR)
    );
    if (obj.godRay.alignToSunLight) {
        const SceneObject* bestSun = nullptr;
        const SceneObject* bestAnyLight = nullptr;
        for (const auto& l : scene.objects) {
            if (l.shape != ShapeType::Light || l.light.intensity <= 0.01f) continue;
            if (l.light.type == LightType::Sun) {
                bestSun = &l;
                break;
            }
            if (!bestAnyLight) bestAnyLight = &l;
        }
        if (bestSun) {
            const glm::vec3 dirToSun = glm::normalize(bestSun->rotation * glm::vec3(0.0f, 0.0f, 1.0f));
            if (glm::length(dirToSun) > 0.1f) lightOriginDirWorld = dirToSun;
        } else if (bestAnyLight) {
            const glm::vec3 delta = bestAnyLight->position - obj.position;
            if (glm::length(delta) > 0.25f) lightOriginDirWorld = glm::normalize(delta);
        }
    }
    glm::vec3 lightDirLocal = glm::normalize(glm::conjugate(rot) * lightOriginDirWorld);
    if (!std::isfinite(lightDirLocal.x) || glm::length(lightDirLocal) < 0.05f) {
        lightDirLocal = glm::normalize(glm::vec3(0.35f, 0.25f, 0.90f));
    }

    // Shadow-map occlusion only when the beams come from the light that casts the real-time shadow
    bool useShadow = false;
    if (shadowReady_ && shadowTex_ != 0) {
        glm::vec3 shadowDirToLight(0.0f);
        if (shadowLightVec_.w < 0.5f) {
            shadowDirToLight = glm::vec3(shadowLightVec_);
        } else {
            shadowDirToLight = glm::vec3(shadowLightVec_) - obj.position;
        }
        if (glm::length(shadowDirToLight) > 1e-4f) {
            useShadow = glm::dot(glm::normalize(shadowDirToLight), lightOriginDirWorld) > 0.94f;
        }
    }

    ogreGodRayShader_.Bind();
    ogreGodRayShader_.SetMat4("uViewProj", viewProj);
    ogreGodRayShader_.SetMat4("uModel", model);
    ogreGodRayShader_.SetMat4("uInvModel", invModel);
    ogreGodRayShader_.SetVec3("uCameraPos", camPos);
    {
        // Orthographic camera: the last row of the view-projection matrix is (0, 0, 0, 1)
        const bool orthoView = std::abs(viewProj[0][3]) < 1e-6f && std::abs(viewProj[1][3]) < 1e-6f &&
                               std::abs(viewProj[2][3]) < 1e-6f;
        glm::vec4 orthoView4(0.0f);
        if (orthoView) {
            const glm::mat4 inv = glm::inverse(viewProj);
            glm::vec4 a = inv * glm::vec4(0.0f, 0.0f, -1.0f, 1.0f);
            glm::vec4 b = inv * glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
            const glm::vec3 dir = glm::vec3(b) / b.w - glm::vec3(a) / a.w;
            if (glm::length(dir) > 1e-5f) orthoView4 = glm::vec4(glm::normalize(dir), 1.0f);
        }
        ogreGodRayShader_.SetVec4("uOrthoView", orthoView4);
    }
    ogreGodRayShader_.SetVec3("uHalfExtents", worldHalf);
    ogreGodRayShader_.SetVec3("uLightDirLocal", lightDirLocal);
    ogreGodRayShader_.SetVec3("uGodRayColor", obj.godRay.color);
    ogreGodRayShader_.SetFloat("uIntensity", obj.godRay.intensity);
    ogreGodRayShader_.SetFloat("uBeamDensity", obj.godRay.beamDensity);
    ogreGodRayShader_.SetFloat("uEdgeSoftness", obj.godRay.edgeSoftness);
    ogreGodRayShader_.SetFloat("uDustSpeed", obj.godRay.dustSpeed);
    ogreGodRayShader_.SetFloat("uTime", elapsedSeconds);
    ogreGodRayShader_.SetInt("uOgreMode", ogreMode ? 1 : 0);
    ogreGodRayShader_.SetInt("uSteps", ogreMode ? 32 : 24);

    ogreGodRayShader_.SetInt("uHasSceneDepth", hasSceneDepth ? 1 : 0);
    ogreGodRayShader_.SetVec4("uViewportRect", viewportRect);
    ogreGodRayShader_.SetMat4("uInvViewProj", glm::inverse(viewProj));
    ogreGodRayShader_.SetInt("uSceneDepth", 6);
    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, hasSceneDepth ? godRayDepthTex_ : 0);

    ogreGodRayShader_.SetInt("uUseShadow", useShadow ? 1 : 0);
    ogreGodRayShader_.SetMat4("uShadowViewProj", shadowViewProj_);
    ogreGodRayShader_.SetFloat("uShadowBias", shadowBias_);
    ogreGodRayShader_.SetInt("uShadowMap", 5);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glActiveTexture(GL_TEXTURE0);

    // Back faces: exactly one fragment per covered pixel, also with the camera inside the volume
    glEnable(GL_CULL_FACE);
    glCullFace(GL_FRONT);
    glBindVertexArray(unitBox_.vao);
    glDrawArrays(GL_TRIANGLES, 0, unitBox_.vertexCount);
    glBindVertexArray(0);
    glCullFace(GL_BACK);
    glDisable(GL_CULL_FACE);

    glActiveTexture(GL_TEXTURE6);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
}

void Renderer::DrawAudioGizmo(const glm::mat4& viewProj, const SceneObject& obj, bool selected) {
    const bool localized = (obj.audio.spatialMode == AudioSpatialMode::Localized);
    const glm::vec3 baseCol = localized ? glm::vec3(1.0f, 0.48f, 0.82f) : glm::vec3(0.32f, 0.82f, 1.0f);
    const glm::vec4 col = selected
        ? glm::vec4(1.0f, 0.72f, 0.24f, 1.0f)
        : glm::vec4(baseCol, 0.90f);

    const glm::mat4 model = glm::translate(glm::mat4(1.0f), obj.position);
    glLineWidth(selected ? 2.5f : 1.5f);
    lineShader_.Bind();
    lineShader_.SetMat4("uViewProj", viewProj);
    lineShader_.SetVec4("uColor", col);

    // Draw sound wave ring(s) around source
    const float r1 = localized ? std::max(obj.audio.minDistanceMeters, 0.5f) : 0.45f;
    lineShader_.SetMat4("uModel", glm::scale(model, glm::vec3(r1 / 0.28f)));
    glBindVertexArray(lightGizmoVao_);
    glDrawArrays(GL_LINES, 10, lightGizmoVertexCount_ - 10);

    if (localized) {
        const float r2 = std::min(obj.audio.maxDistanceMeters, 6.0f);
        lineShader_.SetVec4("uColor", glm::vec4(baseCol, selected ? 0.55f : 0.25f));
        lineShader_.SetMat4("uModel", glm::scale(model, glm::vec3(r2 / 0.28f)));
        glDrawArrays(GL_LINES, 10, lightGizmoVertexCount_ - 10);
    }
    glBindVertexArray(0);
    glLineWidth(1.0f);
}

} // namespace oge
