#pragma once

#include "scene/scene.hpp"

namespace oge {

/// Blender "UV > Cube Projection" (default settings, cube size 2.0, no clip/scale to bounds):
/// each triangle is projected on the axis plane its face normal faces most (X -> YZ, Y -> XZ, Z -> XY),
/// using object-space vertex positions: uv = 0.5 + position / cubeSize.
/// Mesh vertices are triangle lists, so every face keeps its own UVs (same seams as Blender).
void CubeProjectMeshUvs(MeshAsset& mesh, float cubeSize = 2.0f);

/// True when the mesh UVs are exactly the ones CubeProjectMeshUvs makes (projects saved before .oge v25
/// did not record it).
bool MeshUvsAreCubeProjected(const MeshAsset& mesh);

} // namespace oge
