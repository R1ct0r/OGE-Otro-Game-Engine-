#include "NvBlastExtAuthoringMeshCleanerImpl.h"

namespace Nv {
namespace Blast {

Mesh* MeshCleanerImpl::cleanMesh(const Mesh* /*mesh*/) {
    return nullptr;
}

void MeshCleanerImpl::release() {
    delete this;
}

} // namespace Blast
} // namespace Nv
