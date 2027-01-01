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
                p.vel = p.vel * std::pow(0.03f, dt); // slow down
                m_draw->drawDot(p.pos, p.radius * t, color);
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
        float size = static_cast<float>(Mod::get()->getSettingValue<double>("size"));
        int count = static_cast<int>(Mod::get()->getSettingValue<int64_t>("count"));

        this->add(pos, {0, 0}, .35f, 22.f * size, true);
        for (int i = 0; i < count; i++) {
            float angle = randf(0.f, 6.2831853f);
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
