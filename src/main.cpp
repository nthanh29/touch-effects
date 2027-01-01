#include <Geode/Geode.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <Geode/ui/OverlayManager.hpp>
#include <cmath>
#include <random>

using namespace geode::prelude;

static float randf(float a, float b) {
    static std::mt19937 rng{std::random_device{}()};
    return std::uniform_real_distribution<float>(a, b)(rng);
}

class TouchFXLayer : public CCNode {
    struct Particle {
        CCPoint pos, vel;
        float life, maxLife, radius;
        bool ring;
    };
    std::vector<Particle> m_particles;
    CCDrawNode* m_draw = nullptr;

    bool init() override {
        if (!CCNode::init()) return false;
        m_draw = CCDrawNode::create();
        m_draw->setBlendFunc({GL_SRC_ALPHA, GL_ONE}); // glow
        this->addChild(m_draw);
        this->scheduleUpdate();
        return true;
    }

    void add(CCPoint pos, CCPoint vel, float life, float radius, bool ring = false) {
        if (m_particles.size() < 600) {
            m_particles.push_back({pos, vel, life, life, radius, ring});
        }
    }

    void update(float dt) override {
        m_draw->clear();
        auto rgb = Mod::get()->getSettingValue<ccColor3B>("color");

        for (auto& p : m_particles) {
            p.life -= dt;
            if (p.life <= 0.f) continue;

            float t = p.life / p.maxLife; // 1 -> 0
            ccColor4F color{rgb.r / 255.f, rgb.g / 255.f, rgb.b / 255.f, t};

            if (p.ring) {
                float r = p.radius * (1.f - t * t);
                constexpr int segments = 24;
                constexpr float step = 6.2831853f / segments;
                for (int i = 0; i < segments; i++) {
                    CCPoint a{p.pos.x + std::cos(i * step) * r, p.pos.y + std::sin(i * step) * r};
                    CCPoint b{p.pos.x + std::cos((i + 1) * step) * r, p.pos.y + std::sin((i + 1) * step) * r};
                    m_draw->drawSegment(a, b, 1.2f * t, color);
                }
            } else {
                p.pos = p.pos + p.vel * dt;
#include <Geode/Geode.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <Geode/ui/OverlayManager.hpp>
#include <cmath>
#include <random>

using namespace geode::prelude;

static constexpr float TAU = 6.2831853f;

static float randf(float a, float b) {
    static std::mt19937 rng{std::random_device{}()};
    return std::uniform_real_distribution<float>(a, b)(rng);
}

static bool isSekai() {
    return Mod::get()->getSettingValue<std::string>("style") == "Project Sekai";
}

static float sizeSetting() {
    return static_cast<float>(Mod::get()->getSettingValue<double>("size"));
}

static ccColor3B pickColor() {
    if (!isSekai()) return Mod::get()->getSettingValue<ccColor3B>("color");
    static const ccColor3B palette[] = {
        {80, 230, 255}, {255, 110, 190}, {180, 130, 255}, {255, 230, 110}, {255, 255, 255}
    };
    return palette[static_cast<int>(randf(0.f, 4.99f))];
}

static CCPoint polar(CCPoint center, float angle, float r) {
    return {center.x + std::cos(angle) * r, center.y + std::sin(angle) * r};
}

enum class Shape { Dot, Ring, Triangle, Diamond, Sparkle };

class TouchFXLayer : public CCNode {
    struct Particle {
        Shape shape;
        CCPoint pos, vel;
        float life, maxLife, radius, angle, spin;
        ccColor3B color;
        int sides; // only for rings
    };
    std::vector<Particle> m_particles;
    CCDrawNode* m_draw = nullptr;

    bool init() override {
        if (!CCNode::init()) return false;
        m_draw = CCDrawNode::create();
        m_draw->setBlendFunc({GL_SRC_ALPHA, GL_ONE}); // glow
        this->addChild(m_draw);
        this->scheduleUpdate();
        return true;
    }

    void add(Shape shape, CCPoint pos, float speed, float life, float radius, int sides = 24) {
        if (m_particles.size() >= 600) return;
        float dir = randf(0.f, TAU);
        CCPoint vel{std::cos(dir) * speed, std::sin(dir) * speed};
        float spin = shape == Shape::Sparkle ? 0.f : randf(-6.f, 6.f);
        float angle = shape == Shape::Sparkle ? 0.f : randf(0.f, TAU);
        if (shape == Shape::Ring) { angle = TAU / 4; spin = 0.f; }
        m_particles.push_back({shape, pos, vel, life, life, radius, angle, spin, pickColor(), sides});
    }

    void poly(CCPoint* verts, unsigned int count, ccColor4F color) {
        m_draw->drawPolygon(verts, count, color, 0.f, color);
    }

    void diamond(CCPoint c, float angle, float length, float width, ccColor4F color) {
        CCPoint v[4] = {
            polar(c, angle, length), polar(c, angle + TAU / 4, width),
            polar(c, angle + TAU / 2, length), polar(c, angle + TAU * 3 / 4, width)
        };
        this->poly(v, 4, color);
    }

    void update(float dt) override {
        m_draw->clear();

        for (auto& p : m_particles) {
            p.life -= dt;
            if (p.life <= 0.f) continue;

            float t = p.life / p.maxLife; // 1 -> 0
            ccColor4F color{p.color.r / 255.f, p.color.g / 255.f, p.color.b / 255.f, t};
            p.pos = p.pos + p.vel * dt;
            p.vel = p.vel * std::pow(0.03f, dt);
            p.angle += p.spin * dt;
            float r = p.radius * (0.4f + 0.6f * t);

            switch (p.shape) {
                case Shape::Dot:
                    m_draw->drawDot(p.pos, r, color);
                    break;
                case Shape::Ring: {
                    float ringR = p.radius * (1.f - t * t);
                    float step = TAU / p.sides;
                    for (int i = 0; i < p.sides; i++) {
                        m_draw->drawSegment(
                            polar(p.pos, p.angle + i * step, ringR),
                            polar(p.pos, p.angle + (i + 1) * step, ringR),
                            1.2f * t, color
                        );
                    }
                    break;
                }
                case Shape::Triangle: {
                    CCPoint v[3] = {
                        polar(p.pos, p.angle, r),
                        polar(p.pos, p.angle + TAU / 3, r),
                        polar(p.pos, p.angle + TAU * 2 / 3, r)
                    };
                    this->poly(v, 3, color);
                    break;
                }
                case Shape::Diamond:
                    this->diamond(p.pos, p.angle, r, r * 0.55f, color);
                    break;
                case Shape::Sparkle:
                    this->diamond(p.pos, 0.f, r * 1.6f, r * 0.25f, color);
                    this->diamond(p.pos, TAU / 4, r * 1.6f, r * 0.25f, color);
                    break;
            }
        }
        std::erase_if(m_particles, [](Particle const& p) { return p.life <= 0.f; });
    }

public:
    CREATE_FUNC(TouchFXLayer);

    // Lazy lookup: OverlayManager drops its children when textures reload
    static TouchFXLayer* get() {
        auto overlay = OverlayManager::get();
        if (auto node = overlay->getChildByID("fx"_spr)) {
            return static_cast<TouchFXLayer*>(node);
        }
        auto layer = TouchFXLayer::create();
        layer->setID("fx"_spr);
        overlay->addChild(layer);
        return layer;
    }

    void burst(CCPoint pos) {
        float size = sizeSetting();
        int count = static_cast<int>(Mod::get()->getSettingValue<int64_t>("count"));
        bool sekai = isSekai();

        // Sekai: two diamond-shaped waves. Blue Archive: one round ring.
        this->add(Shape::Ring, pos, 0.f, .35f, 24.f * size, sekai ? 4 : 24);
        if (sekai) this->add(Shape::Ring, pos, 0.f, .5f, 34.f * size, 4);

        for (int i = 0; i < count; i++) {
            Shape shape = sekai
                ? (i % 2 ? Shape::Sparkle : Shape::Diamond)
                : (i % 2 ? Shape::Dot : Shape::Triangle);
            float radius = (shape == Shape::Dot ? randf(1.5f, 3.f) : randf(3.f, 6.f)) * size;
            this->add(shape, pos, randf(60.f, 170.f) * size, randf(.3f, .6f), radius);
        }
    }

    void trail(CCPoint pos) {
        float size = sizeSetting();
        Shape shape = isSekai() ? Shape::Sparkle : Shape::Triangle;
        this->add(shape, pos, randf(10.f, 35.f), .3f, randf(2.f, 4.f) * size);
    }
};

class $modify(CCTouchDispatcher) {
    void touches(CCSet* set, CCEvent* event, unsigned int type) {
        bool began = type == CCTOUCHBEGAN;
        bool moved = type == CCTOUCHMOVED && Mod::get()->getSettingValue<bool>("trail");

        if (set && (began || moved)) {
            auto fx = TouchFXLayer::get();
            for (auto it = set->begin(); it != set->end(); ++it) {
                auto pos = static_cast<CCTouch*>(*it)->getLocation();
                began ? fx->burst(pos) : fx->trail(pos);
            }
        }
        CCTouchDispatcher::touches(set, event, type);
    }
};

.2831853f);
            float speed = randf(60.f, 170.f) * size;
            this->add(pos, {std::cos(angle) * speed, std::sin(angle) * speed},
                      randf(.25f, .55f), randf(1.5f, 3.5f) * size);
        }
    }

    void trail(CCPoint pos) {
        float size = static_cast<float>(Mod::get()->getSettingValue<double>("size"));
        this->add(pos, {randf(-25.f, 25.f), randf(-25.f, 25.f)}, .3f, randf(1.5f, 3.f) * size);
    }
};

class $modify(CCTouchDispatcher) {
    void touches(CCSet* set, CCEvent* event, unsigned int type) {
        bool began = type == CCTOUCHBEGAN;
        bool moved = type == CCTOUCHMOVED && Mod::get()->getSettingValue<bool>("trail");

        if (set && (began || moved)) {
            auto fx = TouchFXLayer::get();
            for (auto it = set->begin(); it != set->end(); ++it) {
                auto pos = static_cast<CCTouch*>(*it)->getLocation();
                began ? fx->burst(pos) : fx->trail(pos);
            }
        }
        CCTouchDispatcher::touches(set, event, type);
    }
};
