#pragma once

#include <DirectXMath.h>

struct Ray
{
    DirectX::XMFLOAT3 origin;
    DirectX::XMFLOAT3 dir;      // normalized
};

// Orbit ("turntable") camera. Right mouse stays free for the sand grab.
class OrbitCamera
{
public:
    DirectX::XMFLOAT3 target{ 0.0f, 0.12f, 0.0f };
    float yaw = 0.75f;          // radians, around +Y
    float pitch = 0.60f;        // radians, clamped away from the poles
    float distance = 1.85f;

    void Orbit(float dYaw, float dPitch);
    void Dolly(float steps);
    void Pan(float dxPixels, float dyPixels, float viewportHeight);

    DirectX::XMFLOAT3 Position() const;
    DirectX::XMFLOAT3 Forward() const;

    DirectX::XMMATRIX View() const;
    DirectX::XMMATRIX Proj(float aspect) const;
    DirectX::XMMATRIX ViewProj(float aspect) const;

    // Client pixels -> world ray.
    Ray ScreenPointToRay(float xPx, float yPx, float widthPx, float heightPx) const;

    static constexpr float kNearZ = 0.02f;
    static constexpr float kFarZ = 200.0f;
    static constexpr float kFovY = 1.0471976f;   // 60 degrees
};

// World point -> client pixels; false when the point is behind the camera.
bool WorldToScreen(DirectX::FXMMATRIX viewProj,
                   const DirectX::XMFLOAT3& world,
                   float widthPx, float heightPx,
                   DirectX::XMFLOAT2& outPx);

// Ray vs plane {p : dot(p, normal) = d}; false if parallel or behind the origin.
bool RayPlaneIntersect(const Ray& ray,
                       const DirectX::XMFLOAT3& normal, float d,
                       DirectX::XMFLOAT3& outPoint);
