// Built-in procedural scenes drawn with Direct2D (GPU) at the configured frame-rate cap.
// Every scene can sit on top of an optional background image and reacts to the mouse.
#include "wallpaper.h"

#include <cmath>
#include <random>

namespace walley {

namespace {

struct Particle {
    float x, y, vx, vy, size, alpha, phase;
};

constexpr float kPi = 3.14159265f;

}  // namespace

class SceneWallpaper : public Wallpaper {
public:
    bool Create(HWND host, const Item& item, const Settings& s, std::wstring* error) override {
        host_ = host;
        kind_ = item.scene();
        background_ = item.background;
        fps_ = s.fps;
        audioAllowed_ = s.audioReactive;
        RECT rc;
        GetClientRect(host, &rc);
        width_ = (float)std::max<LONG>(1, rc.right);
        height_ = (float)std::max<LONG>(1, rc.bottom);
        Seed();
        if (!EnsureTarget()) {
            if (error) *error = L"Direct2D is not available.";
            return false;
        }
        lastTime_ = NowSeconds();
        return true;
    }

    void Resize(int w, int h) override {
        float nw = (float)std::max(1, w), nh = (float)std::max(1, h);
        if (nw == width_ && nh == height_) return;
        width_ = nw;
        height_ = nh;
        bgBitmap_.Reset();
        bgSource_.Reset();
        if (target_) target_->Resize(D2D1::SizeU((UINT32)w, (UINT32)h));
        Seed();
        Render(0);
    }

    void SetPaused(bool paused) override {
        paused_ = paused;
        lastTime_ = NowSeconds();
        if (paused) {
            // Keep the last frame but drop the GPU-side background copy while hidden/paused.
            for (auto& b : bands_) b = 0;
        }
    }

    void ApplySettings(const Settings& s) override {
        fps_ = s.fps;
        audioAllowed_ = s.audioReactive;
    }

    double Tick(double now) override {
        if (paused_) return -1;
        float dt = (float)std::min(0.1, now - lastTime_);
        lastTime_ = now;
        Update(dt);
        Render(dt);
        return now + 1.0 / std::max(1, fps_);
    }

    void Paint(HDC, const RECT&) override { Render(0); }

    bool WantsAudio() const override { return audioAllowed_ && kind_ == SceneKind::Visualizer; }

    void OnAudio(const float* bands) override {
        for (int i = 0; i < 128; ++i) bands_[i] = std::max(bands[i], bands_[i] * 0.85f);
    }

private:
    float Rand(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng_); }

    void Seed() {
        particles_.clear();
        float area = width_ * height_;
        int count = 0;
        switch (kind_) {
            case SceneKind::Particles: count = std::clamp((int)(area / 22000), 40, 140); break;
            case SceneKind::Snow: count = std::clamp((int)(area / 7000), 120, 450); break;
            case SceneKind::Rain: count = std::clamp((int)(area / 6000), 150, 500); break;
            case SceneKind::Starfield: count = std::clamp((int)(area / 5000), 200, 600); break;
            default: break;
        }
        for (int i = 0; i < count; ++i) {
            Particle p{};
            p.x = Rand(0, width_);
            p.y = Rand(0, height_);
            p.phase = Rand(0, 2 * kPi);
            switch (kind_) {
                case SceneKind::Particles:
                    p.vx = Rand(-25, 25);
                    p.vy = Rand(-25, 25);
                    p.size = Rand(1.5f, 3.2f);
                    p.alpha = Rand(0.5f, 1.0f);
                    break;
                case SceneKind::Snow:
                    p.size = Rand(1.0f, 4.0f);
                    p.vy = 20 + p.size * 18;
                    p.alpha = 0.35f + p.size / 6.0f;
                    break;
                case SceneKind::Rain:
                    p.size = Rand(0.6f, 1.6f);
                    p.vy = 900 + p.size * 400;
                    p.vx = -120;
                    p.alpha = Rand(0.15f, 0.45f);
                    break;
                case SceneKind::Starfield:
                    // x, y in [-1, 1] space, size = depth (z)
                    p.x = Rand(-1, 1);
                    p.y = Rand(-1, 1);
                    p.size = Rand(0.05f, 1.0f);
                    p.alpha = 1;
                    break;
                default: break;
            }
            particles_.push_back(p);
        }
    }

    bool MousePos(float& mx, float& my) {
        POINT pt;
        if (!GetCursorPos(&pt)) return false;
        ScreenToClient(host_, &pt);
        mx = (float)pt.x;
        my = (float)pt.y;
        return mx >= 0 && my >= 0 && mx < width_ && my < height_;
    }

    void Update(float dt) {
        time_ += dt;
        float mx = 0, my = 0;
        bool mouse = MousePos(mx, my);
        for (auto& p : particles_) {
            switch (kind_) {
                case SceneKind::Particles: {
                    if (mouse) {
                        float dx = p.x - mx, dy = p.y - my, d2 = dx * dx + dy * dy;
                        if (d2 < 140 * 140 && d2 > 1) {
                            float f = (1 - sqrtf(d2) / 140) * 120 * dt;
                            p.vx += dx / sqrtf(d2) * f;
                            p.vy += dy / sqrtf(d2) * f;
                        }
                    }
                    float sp = sqrtf(p.vx * p.vx + p.vy * p.vy);
                    if (sp > 60) { p.vx *= 60 / sp; p.vy *= 60 / sp; }
                    p.x += p.vx * dt;
                    p.y += p.vy * dt;
                    if (p.x < 0) { p.x = 0; p.vx = fabsf(p.vx); }
                    if (p.x > width_) { p.x = width_; p.vx = -fabsf(p.vx); }
                    if (p.y < 0) { p.y = 0; p.vy = fabsf(p.vy); }
                    if (p.y > height_) { p.y = height_; p.vy = -fabsf(p.vy); }
                    break;
                }
                case SceneKind::Snow: {
                    float wind = sinf(time_ * 0.3f) * 25;
                    p.x += (wind + sinf(time_ * 1.3f + p.phase) * 15 * p.size / 4) * dt;
                    p.y += p.vy * dt;
                    if (mouse) {
                        float dx = p.x - mx, dy = p.y - my, d2 = dx * dx + dy * dy;
                        if (d2 < 90 * 90 && d2 > 1) {
                            float d = sqrtf(d2), f = (1 - d / 90) * 160 * dt;
                            p.x += dx / d * f;
                            p.y += dy / d * f;
                        }
                    }
                    if (p.y > height_ + 5) { p.y = -5; p.x = Rand(0, width_); }
                    if (p.x < -10) p.x = width_ + 5;
                    if (p.x > width_ + 10) p.x = -5;
                    break;
                }
                case SceneKind::Rain:
                    p.x += p.vx * dt;
                    p.y += p.vy * dt;
                    if (p.y > height_) { p.y = Rand(-80, 0); p.x = Rand(0, width_ + 100); }
                    break;
                case SceneKind::Starfield: {
                    float speed = 0.25f;
                    if (mouse) speed += 0.6f * (1 - std::min(1.0f, fabsf(mx - width_ / 2) / (width_ / 2)));
                    p.alpha = p.size;  // remember previous depth for streaks
                    p.size -= speed * dt;
                    if (p.size <= 0.02f) {
                        p.x = Rand(-1, 1);
                        p.y = Rand(-1, 1);
                        p.size = 1.0f;
                        p.alpha = 1.0f;
                    }
                    break;
                }
                default: break;
            }
        }
    }

    bool EnsureTarget() {
        if (target_) return true;
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties();
        D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
            host_, D2D1::SizeU((UINT32)width_, (UINT32)height_), D2D1_PRESENT_OPTIONS_IMMEDIATELY);
        if (FAILED(D2DFactory()->CreateHwndRenderTarget(props, hp, &target_))) return false;
        target_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush_);
        bgBitmap_.Reset();
        return true;
    }

    void EnsureBackground() {
        if (bgBitmap_ || background_.empty() || bgFailed_) return;
        if (!bgSource_) {
            UINT w, h;
            if (FAILED(LoadImageScaled(background_, (UINT)width_, (UINT)height_, FitMode::Fill, &bgSource_, &w, &h))) {
                bgFailed_ = true;
                return;
            }
        }
        target_->CreateBitmapFromWicBitmap(bgSource_.Get(), nullptr, &bgBitmap_);
        // The GPU copy is all that is needed from now on.
        if (bgBitmap_) bgSource_.Reset();
    }

    void DrawBackground() {
        EnsureBackground();
        if (bgBitmap_) {
            D2D1_SIZE_F s = bgBitmap_->GetSize();
            target_->DrawBitmap(bgBitmap_.Get(), FitRect(FitMode::Fill, s.width, s.height, width_, height_));
            return;
        }
        // Default backdrop: a subtle vertical gradient per scene.
        D2D1_COLOR_F top, bottom;
        switch (kind_) {
            case SceneKind::Snow: top = D2D1::ColorF(0.05f, 0.08f, 0.16f); bottom = D2D1::ColorF(0.18f, 0.22f, 0.32f); break;
            case SceneKind::Rain: top = D2D1::ColorF(0.04f, 0.05f, 0.07f); bottom = D2D1::ColorF(0.10f, 0.12f, 0.16f); break;
            case SceneKind::Starfield: top = D2D1::ColorF(0, 0, 0.02f); bottom = D2D1::ColorF(0.02f, 0.0f, 0.06f); break;
            case SceneKind::Visualizer: top = D2D1::ColorF(0.03f, 0.02f, 0.08f); bottom = D2D1::ColorF(0.08f, 0.02f, 0.12f); break;
            default: top = D2D1::ColorF(0.02f, 0.06f, 0.12f); bottom = D2D1::ColorF(0.07f, 0.03f, 0.14f); break;
        }
        if (!gradient_) {
            D2D1_GRADIENT_STOP stops[2] = {{0, top}, {1, bottom}};
            ComPtr<ID2D1GradientStopCollection> coll;
            target_->CreateGradientStopCollection(stops, 2, &coll);
            if (coll)
                target_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(0, height_)), coll.Get(), &gradient_);
        }
        if (gradient_) {
            gradient_->SetEndPoint(D2D1::Point2F(0, height_));
            target_->FillRectangle(D2D1::RectF(0, 0, width_, height_), gradient_.Get());
        } else {
            target_->Clear(top);
        }
    }

    void Render(float) {
        if (!EnsureTarget()) return;
        target_->BeginDraw();
        target_->SetTransform(D2D1::Matrix3x2F::Identity());
        DrawBackground();
        switch (kind_) {
            case SceneKind::Particles: DrawParticles(); break;
            case SceneKind::Snow: DrawSnow(); break;
            case SceneKind::Rain: DrawRain(); break;
            case SceneKind::Starfield: DrawStars(); break;
            case SceneKind::Visualizer: DrawVisualizer(); break;
            default: break;
        }
        HRESULT hr = target_->EndDraw();
        if (hr == (HRESULT)D2DERR_RECREATE_TARGET) {
            brush_.Reset();
            gradient_.Reset();
            bgBitmap_.Reset();
            target_.Reset();
        }
        ValidateRect(host_, nullptr);
    }

    void DrawParticles() {
        const float link = std::min(width_, height_) * 0.12f + 40;
        float mx = 0, my = 0;
        bool mouse = MousePos(mx, my);
        size_t n = particles_.size();
        for (size_t i = 0; i < n; ++i) {
            const Particle& a = particles_[i];
            for (size_t j = i + 1; j < n; ++j) {
                const Particle& b = particles_[j];
                float dx = a.x - b.x, dy = a.y - b.y;
                if (fabsf(dx) > link || fabsf(dy) > link) continue;
                float d = sqrtf(dx * dx + dy * dy);
                if (d > link) continue;
                brush_->SetColor(D2D1::ColorF(0.55f, 0.75f, 1.0f, (1 - d / link) * 0.45f));
                target_->DrawLine(D2D1::Point2F(a.x, a.y), D2D1::Point2F(b.x, b.y), brush_.Get(), 1.0f);
            }
            if (mouse) {
                float dx = a.x - mx, dy = a.y - my, d = sqrtf(dx * dx + dy * dy);
                if (d < link * 1.4f) {
                    brush_->SetColor(D2D1::ColorF(1.0f, 0.85f, 0.55f, (1 - d / (link * 1.4f)) * 0.6f));
                    target_->DrawLine(D2D1::Point2F(a.x, a.y), D2D1::Point2F(mx, my), brush_.Get(), 1.0f);
                }
            }
        }
        for (auto& p : particles_) {
            brush_->SetColor(D2D1::ColorF(0.8f, 0.9f, 1.0f, p.alpha));
            target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size, p.size), brush_.Get());
        }
    }

    void DrawSnow() {
        for (auto& p : particles_) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, std::min(1.0f, p.alpha)));
            target_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), p.size, p.size), brush_.Get());
        }
    }

    void DrawRain() {
        for (auto& p : particles_) {
            brush_->SetColor(D2D1::ColorF(0.7f, 0.8f, 0.95f, p.alpha));
            float len = 0.022f * p.vy;
            target_->DrawLine(D2D1::Point2F(p.x, p.y),
                              D2D1::Point2F(p.x - p.vx / p.vy * len, p.y - len), brush_.Get(), p.size);
        }
    }

    void DrawStars() {
        float cx = width_ / 2, cy = height_ / 2, scale = std::max(width_, height_) * 0.5f;
        for (auto& p : particles_) {
            float z = p.size, pz = p.alpha;
            float sx = cx + p.x / z * scale * 0.5f, sy = cy + p.y / z * scale * 0.5f;
            float px = cx + p.x / pz * scale * 0.5f, py = cy + p.y / pz * scale * 0.5f;
            if (sx < -50 || sy < -50 || sx > width_ + 50 || sy > height_ + 50) {
                p.size = 0;  // recycled on next update
                continue;
            }
            float bright = std::min(1.0f, (1 - z) * 1.3f);
            brush_->SetColor(D2D1::ColorF(0.85f, 0.9f, 1.0f, bright));
            float w = std::max(0.6f, (1 - z) * 2.5f);
            target_->DrawLine(D2D1::Point2F(px, py), D2D1::Point2F(sx, sy), brush_.Get(), w);
        }
    }

    void DrawVisualizer() {
        const int bars = 64;
        float gap = width_ / (bars * 2.0f) * 0.25f;
        float bw = width_ / (bars * 2.0f) - gap;
        float base = height_ * 0.92f;
        float maxH = height_ * 0.45f;
        for (int i = 0; i < bars * 2; ++i) {
            // Left channel mirrored on the left half (bass in the centre), right channel on the right.
            int band = i < bars ? (bars - 1 - i) : (i - bars) + 64;
            float v = std::min(1.0f, bands_[band]);
            float idle = 0.012f + 0.008f * sinf(time_ * 2 + i * 0.3f);
            float h = std::max(idle, v) * maxH;
            float x = i * (bw + gap) + gap / 2;
            float hue = (float)i / (bars * 2);
            brush_->SetColor(D2D1::ColorF(0.35f + 0.6f * hue, 0.45f + 0.4f * (1 - v), 1.0f - 0.4f * hue, 0.9f));
            target_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(x, base - h, x + bw, base), bw / 3, bw / 3), brush_.Get());
            // reflection
            brush_->SetColor(D2D1::ColorF(0.35f + 0.6f * hue, 0.5f, 1.0f - 0.4f * hue, 0.18f));
            target_->FillRectangle(D2D1::RectF(x, base + 2, x + bw, base + 2 + h * 0.25f), brush_.Get());
        }
    }

    HWND host_ = nullptr;
    SceneKind kind_ = SceneKind::Particles;
    std::wstring background_;
    int fps_ = 30;
    bool audioAllowed_ = true;
    bool paused_ = false;
    bool bgFailed_ = false;
    float width_ = 1, height_ = 1, time_ = 0;
    double lastTime_ = 0;
    std::vector<Particle> particles_;
    float bands_[128] = {};
    std::mt19937 rng_{12345};

    ComPtr<ID2D1HwndRenderTarget> target_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<ID2D1LinearGradientBrush> gradient_;
    ComPtr<ID2D1Bitmap> bgBitmap_;
    ComPtr<IWICBitmapSource> bgSource_;
};

std::unique_ptr<Wallpaper> CreateSceneWallpaper() { return std::make_unique<SceneWallpaper>(); }

}  // namespace walley
