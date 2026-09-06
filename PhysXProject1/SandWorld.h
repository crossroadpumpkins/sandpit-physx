#pragma once

#include <vector>
#include "PxPhysicsAPI.h"

// Static environment (floor slab, walls): the renderer draws these, PhysX owns the actors.
struct StaticBoxDesc
{
    physx::PxVec3 center;
    physx::PxVec3 halfExtents;
    float r, g, b;
};

// Smaller grains need many more bodies to fill the same pit, so High can stutter.
enum class SandScale { Low = 0, Medium = 1, High = 2 };

struct SandScaleSpec
{
    float halfExtent;       // metres; the grain is twice this on a side
    unsigned grainCount;
    size_t maxGrabbed;      // cap on one scoop, so a grab stays affordable
    const wchar_t* label;
};

// The sand pit: one dynamic box actor per grain plus the static container.
// Boxes rather than spheres, so grains interlock and hold an angle of repose.
class SandWorld
{
public:
    // Counts follow the inverse cube of grain size, so every level holds a
    // similar volume of sand.
    static const SandScaleSpec& ScaleSpec(SandScale scale);
    static constexpr SandScale kDefaultScale = SandScale::Medium;

    static constexpr float kPitHalfWidth = 0.42f;       // inner half-width of the pit
    static constexpr float kWallHeight = 0.45f;
    static constexpr float kWallThickness = 0.03f;
    static constexpr float kFixedTimeStep = 1.0f / 60.0f;

    bool Init(SandScale scale);
    void Shutdown();

    // Caller must refresh anything indexed alongside Grains(): the count changes.
    bool Rebuild(SandScale scale);

    SandScale Scale() const { return m_scale; }
    float GrainHalfExtent() const { return m_grainHalfExtent; }
    size_t MaxGrabbedGrains() const { return ScaleSpec(m_scale).maxGrabbed; }

    // Fixed-step advance; returns the substeps simulated.
    int Step(float dtSeconds);

    // Drops every grain back into its starting formation above the pit.
    void ResetGrains();

    const std::vector<physx::PxRigidDynamic*>& Grains() const { return m_grains; }
    const std::vector<StaticBoxDesc>& StaticBoxes() const { return m_staticBoxes; }

    // Kinematic grains scoop through the pile; releasing returns them to the solver.
    void MakeKinematic(physx::PxRigidDynamic* body, bool kinematic);
    physx::PxScene* Scene() const { return m_scene; }

private:
    void CreateContainer();
    void CreateGrains(unsigned count);
    void DestroyGrains();

    physx::PxDefaultAllocator m_allocator;
    physx::PxDefaultErrorCallback m_errorCallback;

    physx::PxFoundation* m_foundation = nullptr;
    physx::PxPhysics* m_physics = nullptr;
    physx::PxDefaultCpuDispatcher* m_dispatcher = nullptr;
    physx::PxScene* m_scene = nullptr;
    physx::PxMaterial* m_sandMaterial = nullptr;
    physx::PxMaterial* m_groundMaterial = nullptr;
    physx::PxShape* m_grainShape = nullptr;      // shared by every grain

    std::vector<physx::PxRigidDynamic*> m_grains;
    std::vector<StaticBoxDesc> m_staticBoxes;
    float m_accumulator = 0.0f;

    SandScale m_scale = kDefaultScale;
    float m_grainHalfExtent = 0.020f;
};
