// Included inside HomeVoiceSubtitle. Resolve the foreground presenter only
// on Unity's thread, never while the audio callback owns the mailbox lock.
    using Page = Layout::Page;
    using Clock = std::chrono::steady_clock;

    struct Foreground {
        void* scene = nullptr;
        void* screen = nullptr;
        Page page = Page::Other;
    };

    inline std::string_view ClassName(void* object) {
        return Api<const char*>("il2cpp_class_get_name", *static_cast<void**>(object));
    }

    inline Foreground CurrentScreen() {
        static auto instance = Method(Class("Assembly-CSharp.dll", "Campus.Common", "CampusScenePresenterBase"),
            "get_Instance", 0);
        auto scene = Invoke(instance, nullptr);
        if (!Alive(scene)) return {};
        auto screen = Call(scene, "get_TopScreen");
        if (!Alive(screen)) return {};
        return {scene, screen, Layout::Identify(ClassName(screen))};
    }

    inline bool InHierarchy(void* component) {
        return Alive(component) && Unbox<bool>(Call(Call(component, "get_gameObject"), "get_activeInHierarchy"));
    }

    // The header, footer and screen can have different Canvas cameras.
    // Keep the native transforms, not their screen pixels, across resizes.
    struct Control {
        GcRef transform, canvas;

        void Bind(void* component, void* fallback = nullptr) {
            auto t = Alive(component) ? Call(component, "get_transform") : nullptr;
            if (Alive(fallback) && (!Alive(t) || !Unbox<Rect>(Call(t, "get_rect")).Valid()))
                t = Call(fallback, "get_transform");
            transform.Set(t);
            canvas.Set(Alive(t) ? RootCanvas(t) : nullptr);
        }

        Rect Bounds(void* parent, void* target, bool resting = false) const {
            auto t = transform.Get();
            if (!Alive(t) || !Alive(canvas.Get()) || (!resting && !InHierarchy(t))) return {};
            auto rect = Unbox<Rect>(Call(t, "get_rect"));
            if (!rect.Valid()) return {};
            // A hidden login panel may be scaled down to zero. Project its
            // unanimated local rectangle through its parent instead.
            if (resting) {
                auto position = Unbox<V3>(Call(t, "get_localPosition"));
                t = Call(t, "get_parent");
                if (!Alive(t)) return {};
                rect.x += position.x;
                rect.y += position.y;
            }
            V2 lo{}, hi{};
            if (!CanvasPoint(canvas.Get(), target, t, {rect.x, rect.y, 0}, parent, lo) ||
                !CanvasPoint(canvas.Get(), target, t, {rect.Right(), rect.Top(), 0}, parent, hi)) return {};
            return {lo.x, lo.y, hi.x - lo.x, hi.y - lo.y};
        }
    };

    struct ScreenScene final : VoiceSubtitle::Scene, Bubble {
        Page page = Page::Other;
        GcRef presenter, view, content, canvas, model, character, fade;
        Control first, second, tabs, hint;
        Layout::CostumePlacement costume;
        Layout::Anchor loginAnchor{};
        Rect loginArea{};
        Clock::time_point nextCheck{};

        bool Enabled() const override { return Layout::Enabled(page); }
        bool Accepts(std::string_view cue, void*) const override { return Layout::Matches(page, cue); }
        void Hide() override {
            SetVisible(false);
            if (page == Page::Costume) {
                costume = {};
                hasPosition = false;
            }
        }

        void Detach() {
            Playback().Leave(*this);
            Release();
            presenter.Set(); view.Set(); content.Set(); canvas.Set();
            model.Set(); character.Set(); fade.Set();
            first = {}; second = {}; tabs = {}; hint = {};
            costume = {};
            page = Page::Other;
            loginAnchor = {};
            uiFailed = rebuild = false;
        }

        void Bind(const Foreground& fg) {
            auto current = Field<void*>(fg.screen, "_view");
            if (presenter.Get() == fg.screen && view.Get() == current && !uiFailed && IsCurrent(fg)) return;
            Detach();
            page = fg.page;
            presenter.Set(fg.screen);
            view.Set(current);
            const auto& home = Data();
            fontSize = home.fontSize;
            textPadding = home.textPadding;
            minBubbleWidth = home.minBubbleWidth;
            bubbleWidth = home.bubbleWidth;
            auto parent = Call(current, "get_ContentRoot");
            content.Set(parent);
            canvas.Set(RootCanvas(parent));
            if (page == Page::Dearness || page == Page::Costume) {
                model.Set(Field<void*>(fg.screen, "_model"));
                character.Set(Call(model.Get(), "get_Character"));
            }
            switch (page) {
            case Page::Dearness:
            case Page::Costume: {
                auto footer = Field<void*>(Field<void*>(fg.scene, "_footerPresenter"), "_view");
                second.Bind(Field<void*>(footer, "_backButtonRoot"), Field<void*>(footer, "_backButton"));
                if (page == Page::Dearness) {
                    first.Bind(Field<void*>(current, "_goProduceButton"), Field<void*>(current, "_goProduceButtonView"));
                } else {
                    first.Bind(Field<void*>(current, "_setButton"));
                    auto group = Field<void*>(Field<void*>(current, "_selectTab"), "_tabButtonGroup");
                    tabs.Bind(Field<void*>(group, "_firstTabButton"), group);
                    fade.Set(Field<void*>(current, "_uiCanvasGroup"));
                }
                break;
            }
            case Page::Schedule: {
                auto header = Field<void*>(Field<void*>(fg.scene, "_header"), "_view");
                first.Bind(Field<void*>(header, "_headerRemainWeekRoot"));
                second.Bind(Field<void*>(current, "_starGaugeRoot"));
                hint.Bind(Field<void*>(current, "_characterTalkBase"));
                fade.Set(Field<void*>(current, "_contentCanvasGroup"));
                break;
            }
            case Page::Login: {
                first.Bind(Field<void*>(current, ClassName(current) == "DailyLoginBonusScreenView"
                    ? "_title" : "_eventLoginBonusTitle"));
                auto reward = Field<void*>(current, "_loginBonusGetView");
                second.Bind(reward, Field<void*>(reward, "_canvasGroup"));
                break;
            }
            default: break;
            }
        }

        bool IsCurrent(const Foreground& fg) const {
            if (fg.page != page || !fg.screen || fg.screen != presenter.Get() || !InHierarchy(view.Get()) ||
                !Alive(content.Get()) || !Alive(canvas.Get())) return false;
            if (model.Get() && Call(model.Get(), "get_Character") != character.Get()) return false;
            if (page == Page::Schedule && (Field<bool>(fg.screen, "_isStepDeciding") ||
                Field<bool>(fg.screen, "_isStepDecided"))) return false;
            return true;
        }

        bool Prepare() override {
            if (!Alive(content.Get())) return false;
            if (!Alive(root.Get())) BuildBubble(*this, content.Get());
            return true;
        }

        float FollowFade() override {
            if (!Alive(root.Get()) || !Alive(opacity.Get())) return -1;
            if (!Alive(fade.Get())) return page == Page::Costume ? -1.f : 1.f;
            float alpha = Unbox<float>(Call(fade.Get(), "get_alpha"));
            if (!std::isfinite(alpha)) return -1;
            alpha = std::clamp(alpha, 0.f, 1.f);
            if (page == Page::Costume) {
                costume.SetUiVisible(alpha >= 0.999f && InHierarchy(fade.Get()));
                if (!costume.visible && hasPosition) Hide();
                // Keep the root inactive until Arrange writes the restored position.
                return costume.visible ? 1.f : 0.f;
            }
            if (alpha != lastOpacity) {
                Call(opacity.Get(), "set_alpha", {&alpha});
                lastOpacity = alpha;
            }
            return alpha;
        }

        Layout::Anchor Position(Rect area) {
            auto parent = content.Get(), target = canvas.Get();
            const float margin = fontSize * 0.5f;
            if (page == Page::Login) {
                // Cache the reference while the claim panel animates or hides.
                if (loginAnchor.limit > 0 && area.x == loginArea.x && area.y == loginArea.y &&
                    area.width == loginArea.width && area.height == loginArea.height) return loginAnchor;
                loginArea = area;
                loginAnchor = Layout::Login(area, first.Bounds(parent, target, true),
                    second.Bounds(parent, target, true));
                return loginAnchor;
            }
            auto a = first.Bounds(parent, target), b = second.Bounds(parent, target);
            if (page == Page::Dearness || page == Page::Costume) {
                // Content can be inset from the game window after a resize.
                V2 bottom{};
                if (!ScreenToContent(target, parent, {0, 0}, bottom)) return {};
                if (page == Page::Dearness) return Layout::Dearness(area, a, b, bottom.y);
                return Layout::Costume(area, a, b, tabs.Bounds(parent, target), bottom.y);
            }
            auto teacher = hint.Bounds(parent, target);
            return Layout::Schedule(area, a, b, teacher, margin);
        }

        bool Arrange() {
            if (page == Page::Costume && !costume.visible) return false;
            auto area = Unbox<Rect>(Call(content.Get(), "get_rect"));
            if (!area.Valid()) return false;
            auto pos = Position(area);
            if (page == Page::Costume && !costume.Ready(pos, hasPosition)) return false;
            if (!MeasureSubtitle(*this, pos.limit)) return false;
            const auto height = std::ceil((std::max)(fontSize, textHeight) + textPadding.y);
            return PlaceBubble(*this, Call(root.Get(), "get_transform"), area, pos.Box(currentBubbleWidth, height));
        }

        bool Display(const std::string& subtitle) override {
            SetCaption(subtitle);
            if (!Arrange()) return false;
            SetMessage(subtitle);
            return true;
        }
        void Reposition() override {
            const bool previous = hasPosition;
            const bool placed = Arrange();
            if (placed != previous) SetVisible(placed);
            if (!placed) hasPosition = false;
        }
    };

    inline ScreenScene& Extra() { static auto scene = new ScreenScene; return *scene; }
    inline Layout::ScheduleTap scheduleTap;

    inline void PlayOnScreen(HomeScene& home, Event& event) {
        auto& playback = Playback();
        if (!playback.catalog.showCueWhenMissing && !playback.catalog.lines.contains(event.cue)) {
            if (Layout::Matches(Page::Schedule, event.cue)) scheduleTap = {};
            playback.Stop(event.object.Get());
            return;
        }
        Foreground fg;
        try {
            fg = CurrentScreen();
        } catch (const std::exception& error) {
            // Preserve the existing home hooks if a future game changes its window API.
            static bool reported = false;
            if (!reported) Log::ErrorFmt("[VoiceSubtitle] screen lookup: %s", error.what());
            reported = true;
            if (home.shown) fg.page = Page::Home;
        }
        auto& extra = Extra();
        if (fg.page != Page::Schedule || !Layout::Enabled(Page::Schedule)) scheduleTap = {};
        if (!Layout::Enabled(fg.page)) {
            playback.Stop(event.object.Get());
            return;
        }
        if (fg.page == Page::Home && home.shown) {
            playback.Enter(home);
        } else {
            if (!Layout::Matches(fg.page, event.cue) ||
                (fg.page == Page::Schedule && !scheduleTap.Consume(fg.screen, event.cue, event.time))) {
                playback.Stop(event.object.Get());
                return;
            }
            try {
                extra.Bind(fg);
                if (!extra.IsCurrent(fg)) {
                    extra.Detach();
                    return;
                }
                playback.Enter(extra);
                extra.rebuild = !Alive(extra.root.Get());
            } catch (const std::exception& error) {
                Log::ErrorFmt("[VoiceSubtitle] screen bind: %s", error.what());
                extra.Detach();
                return;
            }
        }
        playback.Play(std::move(event.object), event.actor.Get(), event.cue);
    }

    inline bool RefreshScreen(Clock::time_point now) {
        auto& extra = Extra();
        auto& playback = Playback();
        if (extra.page != Page::Other && (!playback.IsActive(extra) || extra.uiFailed ||
            !extra.IsCurrent(CurrentScreen()))) {
            if (scheduleTap.screen == extra.presenter.Get()) scheduleTap = {};
            extra.Detach();
        }
        extra.nextCheck = now + std::chrono::milliseconds(250);
        if (!playback.HasVoice()) return false;
        static auto width = Method(Core("Screen"), "get_width", 0);
        static auto height = Method(Core("Screen"), "get_height", 0);
        static Layout::Viewport viewport;
        const bool resizing = viewport.Update(Unbox<int>(Invoke(width, nullptr)), Unbox<int>(Invoke(height, nullptr)), now);
        return resizing || (extra.page == Page::Costume && !extra.hasPosition);
    }
