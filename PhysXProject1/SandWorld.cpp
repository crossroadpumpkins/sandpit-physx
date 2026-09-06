#include "framework.h"
#include "SandWorld.h"

#include <algorithm>
#include <cmath>
#include <random>
#include <thread>

using namespace physx;

namespace
{
    std::mt19937& Rng()
    {
        static std::mt19937 rng(1337u);
        return rng;
    }

    float RandRange(float lo, float hi)
    {
        std::uniform_real_distribution<float> d(lo, hi);
        return d(Rng());
    }

    PxQuat RandomOrientation()
    {
        // Uniform random unit quaternion (Shoemake).
        const float u1 = RandRange(0.0f, 1.0f);
        const float u2 = RandRange(0.0f, PxTwoPi);
        const float u3 = RandRange(0.0f, PxTwoPi);
        const float s1 = std::sqrt(1.0f - u1);
        const float s2 = std::sqrt(u1);
        return PxQuat(s1 * std::sin(u2), s1 * std::cos(u2), s2 * std::sin(u3), s2 * std::cos(u3));
    }
}

const SandScaleSpec& SandWorld::ScaleSpec(SandScale scale)
{
    static const SandScaleSpec kLow{ 0.030f, 650u, 300u, L"Low - big grains, smoothest" };
    static const SandScaleSpec kMedium{ 0.020f, 2200u, 900u, L"Medium - default" };
    static const SandScaleSpec kHigh{ 0.014f, 6000u, 2200u, L"High - fine grains, may stutter" };

    switch (scale)
    {
    case SandScale::Low:  return kLow;
    case SandScale::High: return kHigh;
    default:              return kMedium;
    }
}

bool SandWorld::Init(SandScale scale)
{
    m_scale = scale;
    m_grainHalfExtent = ScaleSpec(scale).halfExtent;

    m_foundation = PxCreateFoundation(PX_PHYSICS_VERSION, m_allocator, m_errorCallback);
    if (!m_foundation)
        return false;

    m_physics = PxCreatePhysics(PX_PHYSICS_VERSION, *m_foundation, PxTolerancesScale(), true, nullptr);
    if (!m_physics)
        return false;

    PxSceneDesc sceneDesc(m_physics->getTolerancesScale());
    sceneDesc.gravity = PxVec3(0.0f, -9.81f, 0.0f);

    // Leave one core for the render thread.
    const unsigned hw = std::max(2u, std::thread::hardware_concurrency());
    m_dispatcher = PxDefaultCpuDispatcherCreate(std::min(6u, hw - 1u));
    sceneDesc.cpuDispatcher = m_dispatcher;
    sceneDesc.filterShader = PxDefaultSimulationFilterShader;

    // Thousands of boxes resting on each other: exactly what stabilization is for.
    sceneDesc.flags |= PxSceneFlag::eENABLE_STABILIZATION;
    sceneDesc.solverType = PxSolverType::eTGS;   // far better for deep piles than PGS
    sceneDesc.bounceThresholdVelocity = 1.2f;

    m_scene = m_physics->createScene(sceneDesc);
    if (!m_scene)
        return false;

    // High friction, almost no bounce: sand, not a bucket of bouncy dice.
    m_sandMaterial = m_physics->createMaterial(0.95f, 0.90f, 0.02f);
    m_groundMaterial = m_physics->createMaterial(0.90f, 0.85f, 0.02f);

    CreateContainer();
    CreateGrains(ScaleSpec(scale).grainCount);
    return true;
}

void SandWorld::DestroyGrains()
{
    // Actors first: the shared shape outlives them until the last one is gone.
    for (PxRigidDynamic* body : m_grains)
    {
        if (m_scene)
            m_scene->removeActor(*body);
        body->release();
    }
    m_grains.clear();

    if (m_grainShape)
    {
        m_grainShape->release();
        m_grainShape = nullptr;
    }
}

bool SandWorld::Rebuild(SandScale scale)
{
    if (!m_scene || !m_physics)
        return false;

    DestroyGrains();

    m_scale = scale;
    m_grainHalfExtent = ScaleSpec(scale).halfExtent;
    CreateGrains(ScaleSpec(scale).grainCount);
    return true;
}

void SandWorld::CreateContainer()
{
    const float inner = kPitHalfWidth;
    const float t = kWallThickness;
    const float h = kWallHeight;

    // Ground plane at y = 0 catches anything that escapes downwards.
    if (PxRigidStatic* plane = PxCreatePlane(*m_physics, PxPlane(0.0f, 1.0f, 0.0f, 0.0f), *m_groundMaterial))
        m_scene->addActor(*plane);

    struct BoxSpec { PxVec3 center, half; float r, g, b; };
    const BoxSpec specs[] = {
        // Floor slab, top face at y = 0.
        { PxVec3(0.0f, -0.02f, 0.0f), PxVec3(inner + t, 0.02f, inner + t), 0.20f, 0.21f, 0.24f },
        // Four retaining walls.
        { PxVec3( inner + t * 0.5f, h * 0.5f, 0.0f),            PxVec3(t * 0.5f, h * 0.5f, inner + t), 0.26f, 0.27f, 0.31f },
        { PxVec3(-inner - t * 0.5f, h * 0.5f, 0.0f),            PxVec3(t * 0.5f, h * 0.5f, inner + t), 0.26f, 0.27f, 0.31f },
        { PxVec3(0.0f, h * 0.5f,  inner + t * 0.5f),            PxVec3(inner + t, h * 0.5f, t * 0.5f), 0.26f, 0.27f, 0.31f },
        { PxVec3(0.0f, h * 0.5f, -inner - t * 0.5f),            PxVec3(inner + t, h * 0.5f, t * 0.5f), 0.26f, 0.27f, 0.31f },
    };

    for (const BoxSpec& s : specs)
    {
        PxRigidStatic* actor = PxCreateStatic(*m_physics, PxTransform(s.center),
                                              PxBoxGeometry(s.half), *m_groundMaterial);
        if (!actor)
            continue;
        m_scene->addActor(*actor);
        m_staticBoxes.push_back(StaticBoxDesc{ s.center, s.half, s.r, s.g, s.b });
    }
}

void SandWorld::CreateGrains(unsigned count)
{
    const float he = m_grainHalfExtent;

    // One shared (non-exclusive) shape for every grain, not thousands.
    m_grainShape = m_physics->createShape(PxBoxGeometry(he, he, he), *m_sandMaterial, false);
    // The 2 cm default contact offset is grain-sized and makes piles look spongy.
    m_grainShape->setContactOffset(he * 0.25f);
    m_grainShape->setRestOffset(0.0f);

    m_grains.reserve(count);
    for (unsigned i = 0; i < count; ++i)
    {
        PxRigidDynamic* body = m_physics->createRigidDynamic(PxTransform(PxVec3(0.0f, 10.0f, 0.0f)));
        if (!body)
            continue;

        body->attachShape(*m_grainShape);
        PxRigidBodyExt::updateMassAndInertia(*body, 1600.0f);   // ~ density of packed sand

        body->setAngularDamping(0.75f);
        body->setLinearDamping(0.08f);
        body->setSolverIterationCounts(8, 2);
        body->setMaxDepenetrationVelocity(1.5f);
        body->setSleepThreshold(0.004f);
        body->setStabilizationThreshold(0.0015f);
        body->setMaxAngularVelocity(25.0f);
        body->setRigidBodyFlag(PxRigidBodyFlag::eENABLE_SPECULATIVE_CCD, true);

        m_scene->addActor(*body);
        m_grains.push_back(body);
    }

    ResetGrains();
}

void SandWorld::ResetGrains()
{
    const float he = m_grainHalfExtent;
    const float spacing = he * 2.25f;
    const float usable = (kPitHalfWidth - he * 1.5f) * 2.0f;
    const int perRow = std::max(1, static_cast<int>(usable / spacing));

    int index = 0;
    for (PxRigidDynamic* body : m_grains)
    {
        const int layer = index / (perRow * perRow);
        const int inLayer = index % (perRow * perRow);
        const int ix = inLayer % perRow;
        const int iz = inLayer / perRow;

        const float x = -usable * 0.5f + (ix + 0.5f) * spacing + RandRange(-he * 0.2f, he * 0.2f);
        const float z = -usable * 0.5f + (iz + 0.5f) * spacing + RandRange(-he * 0.2f, he * 0.2f);
        const float y = he * 1.2f + layer * spacing;

        MakeKinematic(body, false);
        body->setGlobalPose(PxTransform(PxVec3(x, y, z), RandomOrientation()));
        body->setLinearVelocity(PxVec3(0.0f));
        body->setAngularVelocity(PxVec3(0.0f));
        body->wakeUp();
        ++index;
    }

    m_accumulator = 0.0f;
}

void SandWorld::MakeKinematic(PxRigidDynamic* body, bool kinematic)
{
    if (!body)
        return;
    const bool isKinematic = body->getRigidBodyFlags().isSet(PxRigidBodyFlag::eKINEMATIC);
    if (isKinematic == kinematic)
        return;
    body->setRigidBodyFlag(PxRigidBodyFlag::eKINEMATIC, kinematic);
}

int SandWorld::Step(float dtSeconds)
{
    if (!m_scene)
        return 0;

    // Cap catch-up so one hitch cannot spiral.
    m_accumulator = std::min(m_accumulator + dtSeconds, kFixedTimeStep * 4.0f);

    int steps = 0;
    while (m_accumulator >= kFixedTimeStep)
    {
        m_scene->simulate(kFixedTimeStep);
        m_scene->fetchResults(true);
        m_accumulator -= kFixedTimeStep;
        ++steps;
    }
    return steps;
}

void SandWorld::Shutdown()
{
    m_grains.clear();
    m_staticBoxes.clear();

    if (m_grainShape)
    {
        m_grainShape->release();
        m_grainShape = nullptr;
    }
    if (m_scene)
    {
        m_scene->release();
        m_scene = nullptr;
    }
    if (m_dispatcher)
    {
        m_dispatcher->release();
        m_dispatcher = nullptr;
    }
    if (m_sandMaterial)
    {
        m_sandMaterial->release();
        m_sandMaterial = nullptr;
    }
    if (m_groundMaterial)
    {
        m_groundMaterial->release();
        m_groundMaterial = nullptr;
    }
    if (m_physics)
    {
        m_physics->release();
        m_physics = nullptr;
    }
    if (m_foundation)
    {
        m_foundation->release();
        m_foundation = nullptr;
    }
}
