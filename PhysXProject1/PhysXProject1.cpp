#include "framework.h"
#include "PhysXProject1.h"
#include "Renderer.h"
#include "Camera.h"
#include "SandWorld.h"
#include "InputMap.h"
#include "Options.h"
#include <windowsx.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <random>
#include <vector>

using namespace DirectX;
using namespace physx;

#define MAX_LOADSTRING 100

namespace
{

    constexpr float kDefaultBrushRadiusPx = 100.0f;
    constexpr float kGrabDepthBand = 0.28f;     // m behind the frontmost grain

    constexpr float kMaxFlingSpeed = 6.0f;

    struct GrabbedGrain
    {
        PxRigidDynamic* body;
        PxVec3 offset;      // from the anchor at grab time
        PxQuat rotation;    // frozen while grabbed
    };

    XMFLOAT3 ToXM(const PxVec3& v) { return XMFLOAT3{ v.x, v.y, v.z }; }
    PxVec3 ToPx(const XMFLOAT3& v) { return PxVec3(v.x, v.y, v.z); }

    bool MouseButtonFromMessage(UINT message, WPARAM wParam, MouseButton& out, bool& isDown)
    {
        switch (message)
        {
        case WM_LBUTTONDOWN: out = MouseButton::Left;   isDown = true;  return true;
        case WM_LBUTTONUP:   out = MouseButton::Left;   isDown = false; return true;
        case WM_MBUTTONDOWN: out = MouseButton::Middle; isDown = true;  return true;
        case WM_MBUTTONUP:   out = MouseButton::Middle; isDown = false; return true;
        case WM_RBUTTONDOWN: out = MouseButton::Right;  isDown = true;  return true;
        case WM_RBUTTONUP:   out = MouseButton::Right;  isDown = false; return true;
        case WM_XBUTTONDOWN:
            out = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? MouseButton::X1 : MouseButton::X2;
            isDown = true;
            return true;
        case WM_XBUTTONUP:
            out = (GET_XBUTTON_WPARAM(wParam) == XBUTTON1) ? MouseButton::X1 : MouseButton::X2;
            isDown = false;
            return true;
        default:
            return false;
        }
    }
}

// App state, reached from WndProc through GWLP_USERDATA.
struct App
{
    HWND hwnd = nullptr;
    Renderer renderer;
    SandWorld world;
    OrbitCamera camera;

    // input state
    InputMap input;
    bool actionHeld[static_cast<size_t>(Action::Count)] = {};
    int buttonsDown = 0;        // mouse buttons currently held, for capture bookkeeping
    POINT cursor{ 0, 0 };
    bool focused = false;
    bool hovering = false;
    float brushRadiusPx = kDefaultBrushRadiusPx;

    // grab state
    bool grabbing = false;
    std::vector<GrabbedGrain> grabbed;
    XMFLOAT3 dragPlaneNormal{ 0, 0, 1 };
    float dragPlaneD = 0.0f;
    PxVec3 anchor{ 0, 0, 0 };
    PxVec3 anchorVelocity{ 0, 0, 0 };

    int scaleIndex = static_cast<int>(SandWorld::kDefaultScale);

    // per-grain look
    std::vector<XMFLOAT3> grainColors;
    std::vector<InstanceData> instances;

    bool running = true;

    void BeginGrab();
    void UpdateGrab(float dt);
    void EndGrab(bool fling);
    void Update(float dt);
    void Render();
    bool CurrentAnchor(PxVec3& out) const;

    bool Held(Action a) const { return actionHeld[static_cast<size_t>(a)]; }
    void BeginAction(Action a);
    void EndAction(Action a);
    void ReleaseAllInput();

    void BuildGrainColors();
    void ApplyScale(int newScaleIndex);
};

// Must be re-run after any rebuild: Render indexes this array by grain index.
void App::BuildGrainColors()
{
    std::mt19937 rng(20240823u);
    std::uniform_real_distribution<float> jitter(-0.06f, 0.06f);

    grainColors.clear();
    grainColors.reserve(world.Grains().size());
    for (size_t i = 0; i < world.Grains().size(); ++i)
    {
        const float t = jitter(rng);
        grainColors.push_back(XMFLOAT3{
            std::clamp(0.84f + t, 0.0f, 1.0f),
            std::clamp(0.70f + t * 0.9f, 0.0f, 1.0f),
            std::clamp(0.44f + t * 0.7f, 0.0f, 1.0f) });
    }
}

void App::ApplyScale(int newScaleIndex)
{
    if (newScaleIndex == scaleIndex)
        return;

    EndGrab(false);     // held grains are about to be released
    scaleIndex = newScaleIndex;
    world.Rebuild(static_cast<SandScale>(scaleIndex));
    BuildGrainColors();
}

void App::BeginAction(Action a)
{
    actionHeld[static_cast<size_t>(a)] = true;

    switch (a)
    {
    case Action::GrabSand:    BeginGrab(); break;
    case Action::FlingSand:   EndGrab(true); break;
    case Action::ResetGrains: EndGrab(false); world.ResetGrains(); break;
    case Action::Quit:        DestroyWindow(hwnd); break;
    default:                  break;   // Orbit and Pan act on mouse movement
    }
}

void App::EndAction(Action a)
{
    actionHeld[static_cast<size_t>(a)] = false;

    if (a == Action::GrabSand)
        EndGrab(false);   // releasing drops the sand where it is; Fling throws it
}

void App::ReleaseAllInput()
{
    for (bool& held : actionHeld)
        held = false;
    buttonsDown = 0;
    EndGrab(false);
}

bool App::CurrentAnchor(PxVec3& out) const
{
    const Ray ray = camera.ScreenPointToRay(static_cast<float>(cursor.x), static_cast<float>(cursor.y),
                                            static_cast<float>(renderer.Width()),
                                            static_cast<float>(renderer.Height()));
    XMFLOAT3 hit;
    if (!RayPlaneIntersect(ray, dragPlaneNormal, dragPlaneD, hit))
        return false;
    out = ToPx(hit);
    return true;
}

void App::BeginGrab()
{
    EndGrab(false);

    const float w = static_cast<float>(renderer.Width());
    const float h = static_cast<float>(renderer.Height());
    const XMMATRIX viewProj = camera.ViewProj(w / std::max(h, 1.0f));

    const XMFLOAT3 camPos = camera.Position();
    const XMFLOAT3 camFwd = camera.Forward();
    const XMVECTOR camPosV = XMLoadFloat3(&camPos);
    const XMVECTOR camFwdV = XMLoadFloat3(&camFwd);

    // Pass 1: grains whose projected centre lands inside the brush disc, with
    // their depth along the view axis so only the visible layer is scooped.
    struct Candidate { PxRigidDynamic* body; PxVec3 pos; PxQuat rot; float depth; };
    std::vector<Candidate> candidates;
    candidates.reserve(256);

    float frontDepth = FLT_MAX;
    const float r2 = brushRadiusPx * brushRadiusPx;

    for (PxRigidDynamic* body : world.Grains())
    {
        const PxTransform pose = body->getGlobalPose();
        const XMFLOAT3 world3 = ToXM(pose.p);

        XMFLOAT2 screen;
        if (!WorldToScreen(viewProj, world3, w, h, screen))
            continue;

        const float dx = screen.x - static_cast<float>(cursor.x);
        const float dy = screen.y - static_cast<float>(cursor.y);
        if (dx * dx + dy * dy > r2)
            continue;

        const XMVECTOR toGrain = XMVectorSubtract(XMLoadFloat3(&world3), camPosV);
        const float depth = XMVectorGetX(XMVector3Dot(toGrain, camFwdV));
        frontDepth = std::min(frontDepth, depth);

        candidates.push_back(Candidate{ body, pose.p, pose.q, depth });
    }

    if (candidates.empty())
        return;

    // Pass 2: nearest first, capped for performance.
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& a, const Candidate& b) { return a.depth < b.depth; });

    // Drag plane faces the camera through the frontmost grain, so the sand
    // follows the cursor at the depth it was picked up from.
    dragPlaneNormal = camFwd;
    const XMVECTOR planePoint = XMVectorAdd(camPosV, XMVectorScale(camFwdV, frontDepth));
    dragPlaneD = XMVectorGetX(XMVector3Dot(XMLoadFloat3(&dragPlaneNormal), planePoint));

    PxVec3 anchorPoint;
    if (!CurrentAnchor(anchorPoint))
        return;

    anchor = anchorPoint;
    anchorVelocity = PxVec3(0.0f);

    grabbed.clear();
    grabbed.reserve(std::min(candidates.size(), world.MaxGrabbedGrains()));
    for (const Candidate& c : candidates)
    {
        if (c.depth > frontDepth + kGrabDepthBand)
            break;
        if (grabbed.size() >= world.MaxGrabbedGrains())
            break;

        world.MakeKinematic(c.body, true);
        grabbed.push_back(GrabbedGrain{ c.body, c.pos - anchor, c.rot });
    }

    grabbing = !grabbed.empty();
}

void App::UpdateGrab(float dt)
{
    if (!grabbing)
        return;

    PxVec3 newAnchor;
    if (!CurrentAnchor(newAnchor))
        return;

    if (dt > 1e-5f)
    {
        // Smoothed so one jittery sample cannot become a huge fling.
        const PxVec3 instantaneous = (newAnchor - anchor) / dt;
        anchorVelocity = anchorVelocity * 0.6f + instantaneous * 0.4f;
    }
    anchor = newAnchor;

    for (const GrabbedGrain& g : grabbed)
        g.body->setKinematicTarget(PxTransform(anchor + g.offset, g.rotation));
}

void App::EndGrab(bool fling)
{
    if (grabbed.empty())
    {
        grabbing = false;
        return;
    }

    PxVec3 releaseVelocity(0.0f);
    if (fling)
    {
        releaseVelocity = anchorVelocity;
        const float speed = releaseVelocity.magnitude();
        if (speed > kMaxFlingSpeed)
            releaseVelocity *= kMaxFlingSpeed / speed;
    }

    for (const GrabbedGrain& g : grabbed)
    {
        world.MakeKinematic(g.body, false);
        g.body->setLinearVelocity(releaseVelocity);
        g.body->setAngularVelocity(PxVec3(0.0f));
        g.body->wakeUp();
    }

    grabbed.clear();
    grabbing = false;
}

void App::Update(float dt)
{
    UpdateGrab(dt);
    world.Step(dt);
}

void App::Render()
{
    const float w = static_cast<float>(renderer.Width());
    const float h = static_cast<float>(renderer.Height());
    const XMFLOAT3 camPos = camera.Position();

    renderer.BeginFrame(camera.ViewProj(w / std::max(h, 1.0f)), camPos);

    instances.clear();
    instances.reserve(world.Grains().size() + world.StaticBoxes().size());

    for (const StaticBoxDesc& b : world.StaticBoxes())
    {
        instances.push_back(InstanceData{
            ToXM(b.center), ToXM(b.halfExtents),
            XMFLOAT4{ 0, 0, 0, 1 },
            XMFLOAT3{ b.r, b.g, b.b }, 0.0f });
    }

    const float he = world.GrainHalfExtent();
    const auto& grains = world.Grains();
    for (size_t i = 0; i < grains.size(); ++i)
    {
        const PxTransform pose = grains[i]->getGlobalPose();
        const bool held = grains[i]->getRigidBodyFlags().isSet(PxRigidBodyFlag::eKINEMATIC);
        instances.push_back(InstanceData{
            ToXM(pose.p),
            XMFLOAT3{ he, he, he },
            XMFLOAT4{ pose.q.x, pose.q.y, pose.q.z, pose.q.w },
            grainColors[i],
            held ? 1.0f : 0.0f });
    }

    renderer.DrawBoxes(instances.data(), instances.size());
    if (hovering || grabbing)
        renderer.DrawBrushCircle(static_cast<float>(cursor.x), static_cast<float>(cursor.y),
                                 brushRadiusPx, grabbing);
    renderer.Present();
}

HINSTANCE hInst;
WCHAR szTitle[MAX_LOADSTRING];
WCHAR szWindowClass[MAX_LOADSTRING];

ATOM                MyRegisterClass(HINSTANCE hInstance);
BOOL                InitInstance(HINSTANCE, int, App&);
LRESULT CALLBACK    WndProc(HWND, UINT, WPARAM, LPARAM);
INT_PTR CALLBACK    About(HWND, UINT, WPARAM, LPARAM);

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
                     _In_opt_ HINSTANCE hPrevInstance,
                     _In_ LPWSTR    lpCmdLine,
                     _In_ int       nCmdShow)
{
    UNREFERENCED_PARAMETER(hPrevInstance);
    UNREFERENCED_PARAMETER(lpCmdLine);

    LoadStringW(hInstance, IDS_APP_TITLE, szTitle, MAX_LOADSTRING);
    LoadStringW(hInstance, IDC_PHYSXPROJECT1, szWindowClass, MAX_LOADSTRING);
    MyRegisterClass(hInstance);

    App app;

    // A missing file just leaves the defaults already in place.
    const std::wstring settingsPath = SettingsPath();
    app.input.Load(settingsPath.c_str());
    app.scaleIndex = LoadScaleSetting(settingsPath.c_str(), app.scaleIndex);

    if (!InitInstance(hInstance, nCmdShow, app))
        return FALSE;

    if (!app.renderer.Init(app.hwnd))
        return FALSE;

    if (!app.world.Init(static_cast<SandScale>(app.scaleIndex)))
    {
        MessageBoxW(app.hwnd, L"Failed to initialise PhysX.", L"PhysX", MB_OK | MB_ICONERROR);
        return FALSE;
    }

    app.BuildGrainColors();

    HACCEL hAccelTable = LoadAccelerators(hInstance, MAKEINTRESOURCE(IDC_PHYSXPROJECT1));

    LARGE_INTEGER freq{}, prev{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev);

    double titleTimer = 0.0;
    int framesSinceTitle = 0;

    MSG msg{};
    while (app.running)
    {
        // Wait, then pump input, then draw: the frame uses the newest cursor position.
        app.renderer.WaitForNextFrame();

        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                app.running = false;
                break;
            }
            if (!TranslateAccelerator(msg.hwnd, hAccelTable, &msg))
            {
                TranslateMessage(&msg);
                DispatchMessage(&msg);
            }
        }
        if (!app.running)
            break;

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        float dt = static_cast<float>(static_cast<double>(now.QuadPart - prev.QuadPart) /
                                      static_cast<double>(freq.QuadPart));
        prev = now;
        dt = std::clamp(dt, 0.0f, 0.05f);

        app.Update(dt);
        app.Render();

        titleTimer += dt;
        ++framesSinceTitle;
        if (titleTimer >= 0.5)
        {
            WCHAR title[256];
            swprintf_s(title, L"PhysX Sand Pit  -  %.0f fps  |  %zu grains  |  brush %.0f px  |  holding %zu",
                       framesSinceTitle / titleTimer,
                       app.world.Grains().size(), app.brushRadiusPx, app.grabbed.size());
            SetWindowTextW(app.hwnd, title);
            titleTimer = 0.0;
            framesSinceTitle = 0;
        }
    }

    app.world.Shutdown();
    app.renderer.Shutdown();
    return static_cast<int>(msg.wParam);
}

ATOM MyRegisterClass(HINSTANCE hInstance)
{
    WNDCLASSEXW wcex{};

    wcex.cbSize = sizeof(WNDCLASSEX);
    wcex.style          = CS_HREDRAW | CS_VREDRAW | CS_OWNDC;
    wcex.lpfnWndProc    = WndProc;
    wcex.hInstance      = hInstance;
    wcex.hIcon          = LoadIcon(hInstance, MAKEINTRESOURCE(IDI_PHYSXPROJECT1));
    wcex.hCursor        = LoadCursor(nullptr, IDC_CROSS);
    wcex.hbrBackground  = nullptr;   // Direct3D paints every pixel
    wcex.lpszMenuName   = MAKEINTRESOURCEW(IDC_PHYSXPROJECT1);
    wcex.lpszClassName  = szWindowClass;
    wcex.hIconSm        = LoadIcon(wcex.hInstance, MAKEINTRESOURCE(IDI_SMALL));

    return RegisterClassExW(&wcex);
}

BOOL InitInstance(HINSTANCE hInstance, int nCmdShow, App& app)
{
    hInst = hInstance;

    RECT desired{ 0, 0, 1280, 800 };
    AdjustWindowRect(&desired, WS_OVERLAPPEDWINDOW, TRUE);

    HWND hWnd = CreateWindowW(szWindowClass, szTitle, WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, 0, desired.right - desired.left, desired.bottom - desired.top,
        nullptr, nullptr, hInstance, &app);

    if (!hWnd)
        return FALSE;

    app.hwnd = hWnd;
    ShowWindow(hWnd, nCmdShow);
    UpdateWindow(hWnd);
    return TRUE;
}

LRESULT CALLBACK WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    App* app = reinterpret_cast<App*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));

    switch (message)
    {
    case WM_NCCREATE:
    {
        auto* cs = reinterpret_cast<CREATESTRUCT*>(lParam);
        SetWindowLongPtr(hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        break;
    }

    case WM_SIZE:
        if (app && wParam != SIZE_MINIMIZED)
            app->renderer.Resize(LOWORD(lParam), HIWORD(lParam));
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_CAPTURECHANGED:
        if (app)
            app->ReleaseAllInput();
        return 0;

    case WM_ACTIVATE:
        if (app)
        {
            app->focused = (LOWORD(wParam) != WA_INACTIVE);
            if (!app->focused)
            {
                // Alt-Tab: the matching up-event never arrives.
                app->hovering = false;
                app->ReleaseAllInput();
                if (GetCapture() == hWnd)
                    ReleaseCapture();
            }
        }
        return 0;

    case WM_MOUSEMOVE:
    {
        if (!app)
            break;
        const POINT p{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };

        RECT client{};
        GetClientRect(hWnd, &client);
        const bool inside = PtInRect(&client, p) != FALSE;

        if (inside && !app->hovering)
        {
            // Re-arm the one-shot leave notification. A button-free trip outside
            // breaks delta continuity, so swallow that first sample; a capture
            // drag kept feeding us moves and needs no such repair.
            app->hovering = true;
            TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hWnd, HOVER_DEFAULT };
            TrackMouseEvent(&tme);
            if (app->buttonsDown == 0)
            {
                app->cursor = p;
                return 0;
            }
        }

        const int dx = p.x - app->cursor.x;
        const int dy = p.y - app->cursor.y;
        app->cursor = p;

        if (app->Held(Action::PanCamera))
            app->camera.Pan(static_cast<float>(dx), static_cast<float>(dy),
                            static_cast<float>(app->renderer.Height()));
        else if (app->Held(Action::OrbitCamera))
        {
            const float sens = app->input.lookSensitivity;
            const float vertical = app->input.invertY ? -dy * sens : dy * sens;
            app->camera.Orbit(-dx * sens, vertical);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        if (app)
            app->hovering = false;
        return 0;

    case WM_LBUTTONDOWN: case WM_LBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_XBUTTONDOWN: case WM_XBUTTONUP:
    {
        if (!app)
            break;

        MouseButton button{};
        bool isDown = false;
        if (!MouseButtonFromMessage(message, wParam, button, isDown))
            break;

        Action bound{};
        const bool isBound = app->input.FindMouse(button, bound);

        if (isDown)
        {
            // Seed the drag origin so the first movement delta is zero, not a jump.
            app->cursor = POINT{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ++app->buttonsDown;
            SetCapture(hWnd);
            if (isBound)
                app->BeginAction(bound);
        }
        else
        {
            if (isBound)
                app->EndAction(bound);
            if (app->buttonsDown > 0)
                --app->buttonsDown;
            // Hold capture until the last button is up.
            if (app->buttonsDown == 0 && GetCapture() == hWnd)
                ReleaseCapture();
        }

        // X-button messages return TRUE, unlike the rest.
        return (message == WM_XBUTTONDOWN || message == WM_XBUTTONUP) ? TRUE : 0;
    }

    case WM_MOUSEWHEEL:
    {
        if (!app)
            break;
        const float steps = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
        if (GetKeyState(VK_CONTROL) & 0x8000)
            app->brushRadiusPx = std::clamp(app->brushRadiusPx + steps * 10.0f, 10.0f, 400.0f);
        else
            app->camera.Dolly(steps);
        return 0;
    }

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    {
        if (!app)
            break;

        // Bit 30 marks auto-repeat; without this a held key re-fires Reset.
        if ((lParam & (1LL << 30)) != 0)
            return 0;

        const Binding pressed = BindingFromKeyMessage(lParam);
        Action bound{};
        if (app->input.FindKey(pressed.scanCode, pressed.extended, bound))
        {
            app->BeginAction(bound);
            return 0;
        }
        break;   // unbound keys fall through, so Alt and F10 still reach the menu
    }

    case WM_KEYUP:
    case WM_SYSKEYUP:
    {
        if (!app)
            break;

        const Binding released = BindingFromKeyMessage(lParam);
        Action bound{};
        if (app->input.FindKey(released.scanCode, released.extended, bound))
        {
            app->EndAction(bound);
            return 0;
        }
        break;
    }

    case WM_COMMAND:
        {
            const int wmId = LOWORD(wParam);
            switch (wmId)
            {
            case IDM_ABOUT:
                DialogBox(hInst, MAKEINTRESOURCE(IDD_ABOUTBOX), hWnd, About);
                break;
            case IDM_OPTIONS:
                if (app)
                {
                    // The modal dialog eats our key-ups.
                    app->ReleaseAllInput();
                    if (GetCapture() == hWnd)
                        ReleaseCapture();

                    int scale = app->scaleIndex;
                    if (ShowOptionsDialog(hInst, hWnd, app->input, scale))
                    {
                        const std::wstring path = SettingsPath();
                        app->input.Save(path.c_str());
                        SaveScaleSetting(path.c_str(), scale);
                        app->ApplyScale(scale);
                    }
                }
                break;
            case IDM_EXIT:
                DestroyWindow(hWnd);
                break;
            default:
                return DefWindowProc(hWnd, message, wParam, lParam);
            }
        }
        return 0;

    case WM_DESTROY:
        if (app)
            app->running = false;
        PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return DefWindowProc(hWnd, message, wParam, lParam);
}

// Message handler for about box.
INT_PTR CALLBACK About(HWND hDlg, UINT message, WPARAM wParam, LPARAM lParam)
{
    UNREFERENCED_PARAMETER(lParam);
    switch (message)
    { 
    case WM_INITDIALOG:
        return (INT_PTR)TRUE;

    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL)
        {
            EndDialog(hDlg, LOWORD(wParam));
            return (INT_PTR)TRUE;
        }
        break;
    }
    return (INT_PTR)FALSE;
}
