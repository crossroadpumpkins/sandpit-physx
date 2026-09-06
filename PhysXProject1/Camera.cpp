#include "framework.h"
#include "Camera.h"

#include <algorithm>
#include <cmath>

using namespace DirectX;

void OrbitCamera::Orbit(float dYaw, float dPitch)
{
    yaw += dYaw;
    pitch = std::clamp(pitch + dPitch, -1.45f, 1.45f);
}

void OrbitCamera::Dolly(float steps)
{
    distance = std::clamp(distance * std::pow(0.88f, steps), 0.25f, 40.0f);
}

void OrbitCamera::Pan(float dxPixels, float dyPixels, float viewportHeight)
{
    // A drag moves the pivot about as far as the cursor travels on the focal plane.
    const float worldPerPixel = 2.0f * distance * std::tan(kFovY * 0.5f) / (std::max)(viewportHeight, 1.0f);

    const XMFLOAT3 fwd3 = Forward();
    const XMVECTOR fwd = XMLoadFloat3(&fwd3);
    const XMVECTOR right = XMVector3Normalize(XMVector3Cross(XMVectorSet(0, 1, 0, 0), fwd));
    const XMVECTOR up = XMVector3Normalize(XMVector3Cross(fwd, right));

    XMVECTOR t = XMLoadFloat3(&target);
    t = XMVectorSubtract(t, XMVectorScale(right, dxPixels * worldPerPixel));
    t = XMVectorAdd(t, XMVectorScale(up, dyPixels * worldPerPixel));
    XMStoreFloat3(&target, t);
}

XMFLOAT3 OrbitCamera::Position() const
{
    const float cp = std::cos(pitch);
    return XMFLOAT3{
        target.x + distance * cp * std::sin(yaw),
        target.y + distance * std::sin(pitch),
        target.z + distance * cp * std::cos(yaw)
    };
}

XMFLOAT3 OrbitCamera::Forward() const
{
    const XMFLOAT3 p = Position();
    XMFLOAT3 f;
    XMStoreFloat3(&f, XMVector3Normalize(XMVectorSubtract(XMLoadFloat3(&target), XMLoadFloat3(&p))));
    return f;
}

XMMATRIX OrbitCamera::View() const
{
    const XMFLOAT3 p = Position();
    return XMMatrixLookAtLH(XMLoadFloat3(&p), XMLoadFloat3(&target), XMVectorSet(0, 1, 0, 0));
}

XMMATRIX OrbitCamera::Proj(float aspect) const
{
    return XMMatrixPerspectiveFovLH(kFovY, (std::max)(aspect, 0.01f), kNearZ, kFarZ);
}

XMMATRIX OrbitCamera::ViewProj(float aspect) const
{
    return XMMatrixMultiply(View(), Proj(aspect));
}

Ray OrbitCamera::ScreenPointToRay(float xPx, float yPx, float widthPx, float heightPx) const
{
    const float ndcX = 2.0f * xPx / (std::max)(widthPx, 1.0f) - 1.0f;
    const float ndcY = 1.0f - 2.0f * yPx / (std::max)(heightPx, 1.0f);

    const XMMATRIX vp = ViewProj(widthPx / (std::max)(heightPx, 1.0f));
    const XMMATRIX inv = XMMatrixInverse(nullptr, vp);

    // Direct3D clip space has z in [0, 1].
    XMVECTOR pNear = XMVector3TransformCoord(XMVectorSet(ndcX, ndcY, 0.0f, 1.0f), inv);
    XMVECTOR pFar = XMVector3TransformCoord(XMVectorSet(ndcX, ndcY, 1.0f, 1.0f), inv);

    Ray r;
    XMStoreFloat3(&r.origin, pNear);
    XMStoreFloat3(&r.dir, XMVector3Normalize(XMVectorSubtract(pFar, pNear)));
    return r;
}

bool WorldToScreen(FXMMATRIX viewProj, const XMFLOAT3& world, float widthPx, float heightPx, XMFLOAT2& outPx)
{
    const XMVECTOR clip = XMVector4Transform(XMVectorSet(world.x, world.y, world.z, 1.0f), viewProj);
    const float w = XMVectorGetW(clip);
    if (w <= 1e-4f)
        return false;

    const float ndcX = XMVectorGetX(clip) / w;
    const float ndcY = XMVectorGetY(clip) / w;
    outPx.x = (ndcX * 0.5f + 0.5f) * widthPx;
    outPx.y = (0.5f - ndcY * 0.5f) * heightPx;
    return true;
}

bool RayPlaneIntersect(const Ray& ray, const XMFLOAT3& normal, float d, XMFLOAT3& outPoint)
{
    const XMVECTOR n = XMLoadFloat3(&normal);
    const XMVECTOR o = XMLoadFloat3(&ray.origin);
    const XMVECTOR dir = XMLoadFloat3(&ray.dir);

    const float denom = XMVectorGetX(XMVector3Dot(n, dir));
    if (std::fabs(denom) < 1e-6f)
        return false;

    const float t = (d - XMVectorGetX(XMVector3Dot(n, o))) / denom;
    if (t < 0.0f)
        return false;

    XMStoreFloat3(&outPoint, XMVectorAdd(o, XMVectorScale(dir, t)));
    return true;
}
