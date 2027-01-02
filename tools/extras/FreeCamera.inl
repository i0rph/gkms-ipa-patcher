// 자유 카메라. 저장소 camera.cpp의 세 가지 방식(자유, 따라가기, 1인칭)과 단축키를 따르되, 카메라를 옮기는 방법은 새로 만들었다.
//
// 게임의 카메라는 매 프레임 게임이 정한다. 그래서 화면을 그리기 직전에만 옮겼다가 그린 뒤 바로 되돌린다. 게임은 카메라가 바뀐 것을 모른다.
// 손가락, 키보드(GCKeyboard), 컨트롤러(GCController)로 움직인다. 처음 움직이기 전까지는 게임의 카메라를 그대로 쓴다.
#pragma once
#import <GameController/GameController.h>
#import <QuartzCore/QuartzCore.h>

namespace GakumasLocal::FreeCamera {
    namespace vm = HomeVoiceSubtitle;
    using vm::V3;
    struct Quat { float x, y, z, w; };
    enum Mode { Free, Follow, Eyes, ModeCount };

    inline bool enabled = false;
    inline Mode mode = Free;
    inline bool moved = false;            // 사용자가 한 번이라도 움직였는가
    inline V3 position{};
    inline float yaw = 0, pitch = 0, fov = 40;
    inline float distance = 2.2f, lift = 0; // 따라가기의 거리와 높이
    inline size_t target = 0;
    inline bool front = false;            // 따라가기를 시작하거나 아이돌을 바꾸면 자리를 새로 잡는다
    inline V3 game{};                     // 게임이 정한 카메라 자리
    inline void* lastCamera = nullptr;
    inline bool unfolded = false;         // 막대를 펼쳐 두었는가
    inline bool released = false;         // 카메라를 돌려주었으니 막대도 다시 그려야 한다

    constexpr float kRad = float(M_PI / 180), kMinHeight = 0.9f, kMinFov = 10, kMaxFov = 90;

    // MARK: 계산

    inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
    inline V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
    inline V3 Forward() { return {sinf(yaw * kRad) * cosf(pitch * kRad), -sinf(pitch * kRad), cosf(yaw * kRad) * cosf(pitch * kRad)}; }
    inline V3 Right() { return {cosf(yaw * kRad), 0, -sinf(yaw * kRad)}; }
    inline Quat Turn(float yaw, float pitch) {
        const float sy = sinf(yaw * kRad / 2), cy = cosf(yaw * kRad / 2), sx = sinf(pitch * kRad / 2), cx = cosf(pitch * kRad / 2);
        return {cy * sx, sy * cx, -sy * sx, cy * cx};
    }
    inline void FromRotation(Quat q) {
        yaw = atan2f(2 * (q.x * q.z + q.w * q.y), 1 - 2 * (q.x * q.x + q.y * q.y)) / kRad;
        pitch = -asinf(std::clamp(2 * (q.y * q.z - q.w * q.x), -1.f, 1.f)) / kRad;
    }

    // MARK: 아이돌

    struct Actor { void* self; V3 root, head, facing; };
    inline std::vector<void*> seen, order; // 이번 프레임에 움직인 아이돌, 처음 나온 순서
    inline std::vector<Actor> actors;
    inline void* fresh = nullptr; // 다른 아이돌이 있을 때 새로 나온 아이돌. 견주기만 하고 읽지 않는다
    inline double freshAt = 0;
    using VoidFn = void (*)(void*, void*);
    inline VoidFn actorOrig{};
    inline void ActorUpdate(void* self, void* method) { actorOrig(self, method); if (enabled) seen.push_back(self); }

    /// 값을 돌려주는 유니티 함수. 구조체는 실수 레지스터로 오간다.
    struct Engine {
        void *mainCamera, *getTransform, *getPosition, *setPosition, *getRotation, *setRotation, *getFov, *setFov, *getForward, *bone;
        static void* Code(void* method) { return *static_cast<void**>(method); }
        Engine() {
            auto camera = vm::Core("Camera"), transform = vm::Core("Transform");
            mainCamera = vm::Method(camera, "get_main", 0);
            getTransform = vm::Method(vm::Core("Component"), "get_transform", 0);
            getPosition = vm::Method(transform, "get_position", 0); setPosition = vm::Method(transform, "set_position", 1);
            getRotation = vm::Method(transform, "get_rotation", 0); setRotation = vm::Method(transform, "set_rotation", 1);
            getForward = vm::Method(transform, "get_forward", 0);
            getFov = vm::Method(camera, "get_fieldOfView", 0); setFov = vm::Method(camera, "set_fieldOfView", 1);
            bone = vm::Method(vm::Class("campus-submodule.Runtime.dll", "Campus.Common", "CampusActorController"), "GetHumanBodyBoneTransform", 1);
        }
        void* Main() const { return reinterpret_cast<void* (*)(void*)>(Code(mainCamera))(mainCamera); }
        void* Transform(void* o) const { return reinterpret_cast<void* (*)(void*, void*)>(Code(getTransform))(o, getTransform); }
        V3 Position(void* t) const { return reinterpret_cast<V3 (*)(void*, void*)>(Code(getPosition))(t, getPosition); }
        void Position(void* t, V3 v) const { reinterpret_cast<void (*)(void*, V3, void*)>(Code(setPosition))(t, v, setPosition); }
        Quat Rotation(void* t) const { return reinterpret_cast<Quat (*)(void*, void*)>(Code(getRotation))(t, getRotation); }
        void Rotation(void* t, Quat q) const { reinterpret_cast<void (*)(void*, Quat, void*)>(Code(setRotation))(t, q, setRotation); }
        V3 Forward(void* t) const { return reinterpret_cast<V3 (*)(void*, void*)>(Code(getForward))(t, getForward); }
        float Fov(void* c) const { return reinterpret_cast<float (*)(void*, void*)>(Code(getFov))(c, getFov); }
        void Fov(void* c, float v) const { reinterpret_cast<void (*)(void*, float, void*)>(Code(setFov))(c, v, setFov); }
        void* Bone(void* a, int id) const { return reinterpret_cast<void* (*)(void*, int, void*)>(Code(bone))(a, id, bone); }
    };
    inline const Engine& Unity() { static const Engine engine; return engine; }

    /// 한 프레임에 여러 번 그리면 두 번째부터는 seen이 비어 있다. 그때 목록을 비우면 '다음 아이돌'이 듣지 않는다.
    inline void KeepOrder(double now) {
        static double last = 0;
        if (seen.empty() && now - last < 0.5) return;
        last = now;
        std::erase_if(order, [](void* a) { return std::find(seen.begin(), seen.end(), a) == seen.end(); });
        for (auto self : seen) if (std::find(order.begin(), order.end(), self) == order.end()) {
            if (!order.empty()) { fresh = self; freshAt = now; }
            order.push_back(self);
        }
        seen.clear();
    }
    /// 몸이 향한 쪽. 동작이 몸을 돌려도 root의 방향은 그대로여서, 왼쪽에서 오른쪽 어깨와 골반으로 구한다.
    inline V3 Facing(void* self, V3 root) {
        const auto& unity = Unity();
        V3 across{};
        for (int left : {1, 13}) { // LeftUpperLeg, LeftUpperArm. 오른쪽은 바로 다음 번호다
            auto l = unity.Bone(self, left), r = unity.Bone(self, left + 1);
            if (vm::Alive(l) && vm::Alive(r)) across = across + unity.Position(r) + unity.Position(l) * -1.f;
        }
        const float length = hypotf(across.x, across.z);
        return length > 0.05f ? V3{-across.z / length, 0, across.x / length} : root;
    }
    inline void CollectActors() {
        const auto& unity = Unity();
        KeepOrder(CACurrentMediaTime());
        actors.clear();
        for (auto self : order) {
            constexpr int Head = 10; // UnityEngine.HumanBodyBones
            if (!vm::Alive(self)) continue;
            auto root = unity.Transform(self), head = unity.Bone(self, Head);
            if (vm::Alive(root) && vm::Alive(head)) actors.push_back({self, unity.Position(root), unity.Position(head), Facing(self, unity.Forward(root))});
        }
    }

    // MARK: 움직이기. 단위는 초당 미터와 도이고 step은 지난 시간이다.

    inline void Move(float right, float up, float forward) {
        if (!right && !up && !forward) return;
        if (mode == Free) { position = position + Right() * right + Forward() * forward; position.y += up; }
        else if (mode == Follow) { distance = std::clamp(distance - forward, 0.6f, 12.f); lift = std::clamp(lift + up, -0.6f, 1.5f); yaw += right * 25; }
        moved = true;
    }
    inline void Look(float right, float down) {
        if (!right && !down) return;
        yaw = fmodf(yaw + right, 360); pitch = std::clamp(pitch + down, -80.f, 80.f);
        moved = true;
    }
    inline void Zoom(float amount) { if (amount) { fov = std::clamp(fov + amount, kMinFov, kMaxFov); moved = true; } }
    inline void Reset() { moved = false; mode = Free; distance = 2.2f; lift = 0; target = 0; front = false; lastCamera = nullptr; }
    inline void NextMode() { mode = Mode((mode + 1) % ModeCount); if (mode == Eyes) yaw = pitch = 0; front = mode == Follow; if (mode != Free) fov = MAX(fov, mode == Eyes ? 60 : 40); moved = true; } // 게임이 가까이 잡던 좁은 화각을 그대로 쓰면 머리가 잘린다
    inline void NextActor(int by) { if (!order.empty()) { target = (target % order.size() + order.size() + by) % order.size(); front = mode == Follow; Log::InfoFmt("[Camera] idol %zu of %zu", target + 1, order.size()); } }

    /// 라이브를 끝내면 게임은 멈춘 아이돌을 숨겨 둔 채 인사하는 아이돌을 새로 만든다. 그대로 두면 1인칭과 따라가기가 숨은 아이돌에 머문다.
    /// 살아 있는 아이돌은 가만히 서 있어도 머리가 조금씩 움직인다. 보던 아이돌이 꼼짝하지 않는데 새 아이돌이 나왔으면 그쪽을 본다.
    inline void TurnToFresh(double now) {
        static void* who = nullptr; static V3 head{}; static double since = 0;
        if (mode == Free || actors.empty()) { who = nullptr; return; }
        const auto& actor = actors[target % actors.size()];
        if (who != actor.self || head.x != actor.head.x || head.y != actor.head.y || head.z != actor.head.z) { who = actor.self; head = actor.head; since = now; }
        if (!fresh || now - freshAt > 3 || now - since < 0.3) return;
        for (size_t i = 0; i < actors.size(); i++) if (actors[i].self == fresh && fresh != who) { target = i; front = mode == Follow; fresh = nullptr; Log::InfoFmt("[Camera] turned to the new idol"); return; }
    }

    /// 지금 카메라를 옮겨 둘 것인가. 의상을 갈아입힐 때처럼 따라갈 아이돌이 없는 동안에는, 처음 자리에 멈춰 있지 않게 게임의 카메라로 보여 준다.
    inline bool Holding() { return enabled && moved && (mode == Free || !actors.empty()); }

    // MARK: 장면이 끝나면 돌려주기

    /// 게임은 라이브에서 나와 다른 화면으로 가도 같은 카메라를 쓴다. 옮긴 채로 두면 1인칭으로 라이브를 나온 뒤 의상 미리 보기가 머릿속에서 본 것처럼 검게 나온다.
    /// 그래서 카메라를 옮긴 장면의 아이돌을 기억해 두고, 모두 사라지면 카메라를 돌려준다. 아이돌이 없는 화면에서 옮긴 카메라는 아이돌이 나오면 돌려준다.
    /// 의상을 갈아입힐 때도 게임은 아이돌을 없애고 새로 만든다. 2초 안에 다시 나오고 게임의 카메라가 그 자리에 있으면 같은 장면으로 보고, 옮긴 카메라를 그대로 둔다.
    inline bool SceneOver() {
        static auto& cast = *new std::vector<vm::GcRef>; // 게임이 꺼질 때 지우지 않는다
        static bool watching = false;
        static V3 seat{};       // 기억한 아이돌이 마지막으로 있었을 때 게임이 정한 카메라 자리
        static double last = 0; // 그 시각
        if (!moved && !unfolded) { cast.clear(); watching = false; return false; }
        const double now = CACurrentMediaTime();
        if (watching && (cast.empty() ? moved && !actors.empty() : std::none_of(cast.begin(), cast.end(), [](auto& a) { return vm::Alive(a.Get()); }))) {
            const float gap = hypotf(hypotf(game.x - seat.x, game.y - seat.y), game.z - seat.z);
            if (cast.empty() || now - last > 2 || (!actors.empty() && gap > 0.3f)) { cast.clear(); watching = false; return true; }
            if (actors.empty()) return false; // 새로 나오기를 기다린다
            cast.clear();
        }
        watching = true; seat = game; last = now;
        for (auto& actor : actors) {
            if (std::any_of(cast.begin(), cast.end(), [&](auto& a) { return a.Get() == actor.self; })) continue;
            cast.emplace_back(); cast.back().Set(actor.self);
        }
        return false;
    }

    // MARK: 그리기

    /// 따라가기를 시작할 자리. 게임 카메라와 아이돌 사이는 대개 비어 있으므로 그쪽에서, 게임 카메라보다 멀지 않게 본다.
    /// 보던 방향을 그대로 쓰거나 정면에서 보면 벽이나 가구에 가려지는 아이돌이 있다.
    inline void Face(const Actor& actor) {
        const float x = actor.head.x - game.x, z = actor.head.z - game.z;
        yaw = atan2f(x, z) / kRad; pitch = 0;
        distance = MIN(distance, MAX(1.2f, hypotf(x, z)));
    }

    /// 카메라를 둘 자리를 정한다. 아이돌이 있으면 허리보다 낮게 내려가지 않는다.
    inline void Place(V3& at, float& turn, float& tilt) {
        float floor = -INFINITY;
        for (auto& actor : actors) floor = MAX(floor, actor.root.y + kMinHeight);
        at = position; turn = yaw; tilt = pitch;
        if (mode != Free && !actors.empty()) {
            const auto& actor = actors[target % actors.size()];
            if (front) { front = false; Face(actor); turn = yaw; }
            static void* who = nullptr; static Mode was = Free;
            const bool same = who == actor.self && was == mode;
            who = actor.self; was = mode;
            if (mode == Eyes) {
                static V3 look{};
                look = same ? look + (actor.facing + look * -1.f) * 0.2f : actor.facing;
                turn = atan2f(look.x, look.z) / kRad + yaw;
                at = actor.head + look * 0.16f; at.y += 0.05f;
            } else {
                static V3 smooth{};
                const V3 focus{actor.head.x, actor.head.y - 0.05f + lift, actor.head.z};
                smooth = same ? smooth + (focus + smooth * -1.f) * 0.2f : focus;
                // 높이만 막으면 아이돌이 화면에서 벗어나므로, 낮아지기 전에 각도를 멈춘다
                tilt = pitch = MAX(pitch, asinf(std::clamp((floor - smooth.y) / distance, -1.f, 0.98f)) / kRad);
                at = smooth + Forward() * -distance;
            }
        }
        if (at.y < floor) { at.y = floor; if (mode == Free) position.y = floor; }
    }

    void Input(float step);

    using RenderFn = void (*)(void*, void*, void*, void*);
    inline RenderFn renderOrig{};
    inline void Render(void* pipeline, void* loop, void* request, void* method) {
        void *camera = nullptr, *transform = nullptr; V3 before{}; Quat turned{}; float lens = 0;
        if (enabled) try {
            const auto& unity = Unity();
            CollectActors();
            camera = unity.Main();
            if (!vm::Alive(camera)) camera = nullptr;
            if (camera) {
                transform = unity.Transform(camera); before = unity.Position(transform); turned = unity.Rotation(transform); lens = unity.Fov(camera); game = before;
                if (camera != lastCamera) { lastCamera = camera; moved = false; } // 장면이 바뀌었다
            }
            // 목록처럼 3D가 없는 화면에는 카메라도 없다. 그때도 살펴야 막대가 펼쳐진 채로 남아 화면을 끄는 손가락을 가로채지 않는다.
            if (SceneOver()) { Reset(); lastCamera = camera; unfolded = false; released = true; Log::InfoFmt("[Camera] scene over, given back"); }
            if (camera) {
                if (!moved) { position = before; FromRotation(turned); fov = std::clamp(lens, kMinFov, kMaxFov); }
                static double last = 0;
                const double now = CACurrentMediaTime();
                Input(float(std::clamp(now - last, 0.0, 0.1))); last = now;
                static bool told = false;
                if (moved != told) { told = moved; Log::InfoFmt("[Camera] %s at %.2f %.2f %.2f, actors %zu", moved ? "moving" : "released", position.x, position.y, position.z, actors.size()); }
                TurnToFresh(now);
                if (Holding()) {
                    V3 at; float turn, tilt;
                    Place(at, turn, tilt);
                    unity.Position(transform, at); unity.Rotation(transform, Turn(turn, tilt)); unity.Fov(camera, fov);
                } else camera = nullptr;
            }
        } catch (const std::exception& e) { camera = nullptr; enabled = false; Log::ErrorFmt("[Camera] %s", e.what()); }
        renderOrig(pipeline, loop, request, method);
        if (camera) { const auto& unity = Unity(); unity.Position(transform, before); unity.Rotation(transform, turned); unity.Fov(camera, lens); }
    }

    /// 초점 흐림은 게임의 카메라 거리에 맞춰져 있어서, 카메라를 옮긴 동안에는 끈다.
    using BoolFn = bool (*)(void*, void*);
    inline BoolFn blurOrig{};
    inline bool Blur(void* self, void* method) { return Holding() ? false : blurOrig(self, method); }

    inline void Install(HookInstaller* installer) {
        auto hook = [&](void* klass, const char* name, int count, auto replacement, auto& original) { vm::InstallOne(installer, klass, name, count, replacement, original); };
        hook(vm::Class("campus-submodule.Runtime.dll", "Campus.Common", "CampusActorController"), "LateUpdate", 0, ActorUpdate, actorOrig);
        hook(vm::Class("UnityEngine.CoreModule.dll", "UnityEngine.Rendering", "RenderPipelineManager"), "DoRenderLoop_Internal", 3, Render, renderOrig);
        try { hook(vm::Class("Unity.RenderPipelines.Universal.Runtime.dll", "VL.Rendering", "VLDOF"), "IsActive", 0, Blur, blurOrig); }
        catch (const std::exception& e) { Log::ErrorFmt("[Camera] blur: %s", e.what()); }
    }
}

// MARK: 손가락으로 움직이는 판

@interface GKCameraPad : UIView <UIGestureRecognizerDelegate>
@end
@implementation GKCameraPad {
    UIButton *_hand, *_mode, *_next, *_reset;
    UISlider *_lens;
    UIStackView *_bar;
    CGPoint _spot; // 끌어서 옮겨 둔 만큼
}
- (instancetype)initWithFrame:(CGRect)frame {
    if (!(self = [super initWithFrame:frame])) return nil;
    self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    self.multipleTouchEnabled = YES;
    UIPanGestureRecognizer *look = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(look:)];
    look.maximumNumberOfTouches = 1;
    UIPanGestureRecognizer *move = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(move:)];
    move.minimumNumberOfTouches = 2;
    move.allowedScrollTypesMask = UIScrollTypeMaskAll;
    UIPinchGestureRecognizer *pinch = [[UIPinchGestureRecognizer alloc] initWithTarget:self action:@selector(pinch:)];
    for (UIGestureRecognizer *g in @[look, move, pinch]) { g.delegate = self; [self addGestureRecognizer:g]; }

    _hand = [self button:@"video.fill" label:@"카메라 조작" action:@selector(toggle)];
    _mode = [self button:nil label:@"카메라 모드" action:@selector(nextMode)];
    // person.2.fill은 쓰지 않는다. 게임이 쓰는 사진 보관함 기능이 이 기호의 단추를 VoiceOver에서 '공유 보관함'으로 바꿔 읽는다.
    _next = [self button:@"person.2" label:@"다음 아이돌" action:@selector(nextActor)];
    _reset = [self button:@"arrow.counterclockwise" label:@"카메라 리셋" action:@selector(reset)];
    _lens = [UISlider new];
    _lens.minimumValue = GakumasLocal::FreeCamera::kMinFov; _lens.maximumValue = GakumasLocal::FreeCamera::kMaxFov;
    _lens.accessibilityLabel = @"화각"; _lens.minimumTrackTintColor = UIColor.whiteColor; _lens.maximumTrackTintColor = [UIColor colorWithWhite:1 alpha:0.35];
    [_lens addTarget:self action:@selector(lens) forControlEvents:UIControlEventValueChanged];
    [_lens.widthAnchor constraintEqualToConstant:96].active = YES;
    _bar = [[UIStackView alloc] initWithArrangedSubviews:@[_hand, _mode, _next, _lens, _reset]];
    _bar.spacing = 8; _bar.alignment = UIStackViewAlignmentCenter;
    _bar.layoutMargins = UIEdgeInsetsMake(4, 8, 4, 8); _bar.layoutMarginsRelativeArrangement = YES;
    _bar.backgroundColor = [UIColor colorWithWhite:0 alpha:0.55]; _bar.layer.cornerRadius = 26; _bar.tintColor = UIColor.whiteColor;
    _bar.translatesAutoresizingMaskIntoConstraints = NO;
    [self addSubview:_bar];
    // 게임의 단추가 거의 없는 왼쪽 가운데에 두고, 가리면 끌어서 옮긴다.
    [_bar addGestureRecognizer:[[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(drag:)]];
    [NSLayoutConstraint activateConstraints:@[[_bar.centerYAnchor constraintEqualToAnchor:self.safeAreaLayoutGuide.centerYAnchor],
        [_bar.leadingAnchor constraintEqualToAnchor:self.safeAreaLayoutGuide.leadingAnchor constant:8]]];
    [self show];
    return self;
}
- (UIButton *)button:(NSString *)symbol label:(NSString *)label action:(SEL)action {
    UIButton *button = [UIButton buttonWithType:UIButtonTypeSystem];
    if (symbol) [button setImage:[UIImage systemImageNamed:symbol] forState:UIControlStateNormal];
    button.titleLabel.font = [UIFont systemFontOfSize:15 weight:UIFontWeightSemibold];
    button.accessibilityLabel = label;
    [button addTarget:self action:action forControlEvents:UIControlEventTouchUpInside];
    [button.heightAnchor constraintEqualToConstant:44].active = YES;
    [button.widthAnchor constraintGreaterThanOrEqualToConstant:44].active = YES;
    return button;
}
- (void)show {
    using namespace GakumasLocal::FreeCamera;
    NSArray *names = @[@"자유", @"따라가기", @"1인칭"];
    [_mode setTitle:names[mode] forState:UIControlStateNormal];
    _mode.accessibilityValue = names[mode];
    _hand.tintColor = unfolded ? UIColor.systemOrangeColor : UIColor.whiteColor;
    _hand.accessibilityValue = unfolded ? @"켜짐" : @"꺼짐";
    for (UIView *view in @[_mode, _lens, _reset]) view.hidden = !unfolded;
    _next.hidden = !unfolded || mode == Free;
    if (!_lens.isTracking) _lens.value = fov;
    [self setNeedsLayout];
}
/// 카메라 조작을 끈 동안에는 단추 말고는 모두 게임이 받는다.
- (UIView *)hitTest:(CGPoint)point withEvent:(UIEvent *)event {
    UIView *hit = [super hitTest:point withEvent:event];
    return hit == self && !GakumasLocal::FreeCamera::unfolded ? nil : hit;
}
- (BOOL)gestureRecognizer:(UIGestureRecognizer *)a shouldRecognizeSimultaneouslyWithGestureRecognizer:(UIGestureRecognizer *)b { return a.view == b.view; }
- (void)drag:(UIPanGestureRecognizer *)g {
    CGPoint d = [g translationInView:self]; [g setTranslation:CGPointZero inView:self];
    _spot = [self inside:CGPointMake(_bar.transform.tx + d.x, _bar.transform.ty + d.y)];
    _bar.transform = CGAffineTransformMakeTranslation(_spot.x, _spot.y);
}
/// 막대가 화면 안에 남는 가장 가까운 자리.
- (CGPoint)inside:(CGPoint)t {
    CGRect room = self.safeAreaLayoutGuide.layoutFrame;
    CGSize size = _bar.bounds.size;
    CGFloat x = _bar.center.x - size.width / 2, y = _bar.center.y - size.height / 2; // 옮기기 전 자리
    return CGPointMake(MAX(CGRectGetMinX(room) - x, MIN(t.x, CGRectGetMaxX(room) - size.width - x)),
                       MAX(CGRectGetMinY(room) - y, MIN(t.y, CGRectGetMaxY(room) - size.height - y)));
}
/// 끝에 둔 막대를 펼치거나 창이 줄어도 안으로 당기고, 다시 접으면 옮겨 둔 자리로 돌아간다.
- (void)layoutSubviews {
    [super layoutSubviews];
    CGPoint t = [self inside:_spot];
    _bar.transform = CGAffineTransformMakeTranslation(t.x, t.y);
}
- (void)toggle { GakumasLocal::FreeCamera::unfolded = !GakumasLocal::FreeCamera::unfolded; [self show]; }
- (void)nextMode { GakumasLocal::FreeCamera::NextMode(); [self show]; }
- (void)nextActor { GakumasLocal::FreeCamera::NextActor(1); }
- (void)reset { GakumasLocal::FreeCamera::Reset(); [self show]; }
- (void)lens { GakumasLocal::FreeCamera::Zoom(_lens.value - GakumasLocal::FreeCamera::fov); }
- (void)look:(UIPanGestureRecognizer *)g {
    CGPoint d = [g translationInView:self]; [g setTranslation:CGPointZero inView:self];
    const float k = 0.12f * GakumasLocal::FreeCamera::fov / 40;
    GakumasLocal::FreeCamera::Look(float(-d.x) * k, float(-d.y) * k);
}
- (void)move:(UIPanGestureRecognizer *)g {
    CGPoint d = [g translationInView:self]; [g setTranslation:CGPointZero inView:self];
    GakumasLocal::FreeCamera::Move(float(-d.x) * 0.004f, float(d.y) * 0.004f, 0);
}
- (void)pinch:(UIPinchGestureRecognizer *)g {
    GakumasLocal::FreeCamera::Move(0, 0, float(log(MAX(g.scale, 0.01))) * 1.5f); g.scale = 1;
}
@end

namespace GakumasLocal::FreeCamera {
    inline GKCameraPad* pad = nil;

    /// 키보드와 컨트롤러는 누르고 있는 동안 계속 움직이므로 프레임마다 읽는다.
    inline void Input(float step) {
        static NSMutableSet<NSNumber*>* held = [NSMutableSet new];
        auto once = [&](int id, bool down) { // 누른 순간에만 참
            const bool first = down && ![held containsObject:@(id)];
            if (down) [held addObject:@(id)]; else [held removeObject:@(id)];
            return first;
        };
        const float walk = 1.5f * step, turn = 60 * step * fov / 40, lens = 25 * step;
        bool changed = false;
        if (GCKeyboardInput* keys = GCKeyboard.coalescedKeyboard.keyboardInput) {
            auto down = [&](GCKeyCode code) { return bool([keys buttonForKeyCode:code].pressed); };
            auto axis = [&](GCKeyCode plus, GCKeyCode minus) { return float(down(plus)) - float(down(minus)); };
            const float fast = down(GCKeyCodeLeftShift) ? 3 : 1;
            Move(axis(GCKeyCodeKeyD, GCKeyCodeKeyA) * walk * fast, axis(GCKeyCodeSpacebar, GCKeyCodeLeftControl) * walk * fast, axis(GCKeyCodeKeyW, GCKeyCodeKeyS) * walk * fast);
            Look(axis(GCKeyCodeRightArrow, GCKeyCodeLeftArrow) * turn, axis(GCKeyCodeDownArrow, GCKeyCodeUpArrow) * turn);
            Zoom(axis(GCKeyCodeKeyE, GCKeyCodeKeyQ) * lens);
            if (once(1, down(GCKeyCodeKeyR))) { Reset(); changed = true; }
            if (once(2, down(GCKeyCodeKeyF))) { NextMode(); changed = true; }
            if (once(3, down(GCKeyCodeKeyL))) NextActor(1);
            if (once(4, down(GCKeyCodeKeyJ))) NextActor(-1);
        }
        if (GCExtendedGamepad* game = GCController.current.extendedGamepad) {
            auto stick = [](GCControllerAxisInput* a) { return fabsf(a.value) < 0.12f ? 0.f : a.value; };
            Move(stick(game.leftThumbstick.xAxis) * walk * 1.5f, (game.rightTrigger.value - game.leftTrigger.value) * walk, stick(game.leftThumbstick.yAxis) * walk * 1.5f);
            Look(stick(game.rightThumbstick.xAxis) * turn * 1.5f, -stick(game.rightThumbstick.yAxis) * turn * 1.5f);
            Zoom((float(game.rightShoulder.pressed) - float(game.leftShoulder.pressed)) * lens);
            if (once(5, game.dpad.up.pressed)) { Reset(); changed = true; }
            if (once(6, game.buttonY.pressed)) { NextMode(); changed = true; }
            if (once(7, game.dpad.right.pressed)) NextActor(1);
            if (once(8, game.dpad.left.pressed)) NextActor(-1);
        }
        if (changed) [pad show];
    }

    /// 설정을 켜고 끌 때와 매 프레임. 게임이 화면을 새로 만들면 판도 다시 올린다.
    inline void FrameUpdate(bool on) {
        if (!on || !renderOrig) {
            if (enabled) { enabled = unfolded = false; Reset(); seen.clear(); order.clear(); [pad removeFromSuperview]; pad = nil; }
            return;
        }
        enabled = true;
        if (released) { released = false; [pad show]; }
        UIView* game = [UIApplication.sharedApplication.delegate respondsToSelector:@selector(window)] ? UIApplication.sharedApplication.delegate.window.rootViewController.viewIfLoaded : nil;
        if (!game) return;
        if (!pad) pad = [[GKCameraPad alloc] initWithFrame:game.bounds];
        if (pad.superview != game) { pad.frame = game.bounds; [game addSubview:pad]; }
    }
}
