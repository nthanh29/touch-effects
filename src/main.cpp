#include <Geode/Geode.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/OverlayManager.hpp>
#include <algorithm>
#include <cmath>
#include <random>

using namespace geode::prelude;

static constexpr float TAU = 6.2831853f;

static float randf(float a, float b) {
    static std::mt19937 rng{std::random_device{}()};
    return std::uniform_real_distribution<float>(a, b)(rng);
}

static CCPoint polar(CCPoint c, float angle, float r) {
    return {c.x + std::cos(angle) * r, c.y + std::sin(angle) * r};
}

// ---------- Options shown in the editor (saved values) ----------
struct Option {
    char const* key;
    char const* label;
    int min, max, step, def;
    std::vector<char const*> names;
};

static std::vector<char const*> const COLOR_NAMES = {
    "White", "Red", "Orange", "Yellow", "Green", "Cyan", "Blue", "Purple", "Pink", "Rainbow"
};

static std::vector<Option> const OPTIONS = {
    {"shape", "Shape", 0, 4, 1, 1, {"Dot", "Triangle", "Square", "Diamond", "Sparkle"}},
    {"ring", "Ring", 0, 3, 1, 1, {"None", "Circle", "Triangle", "Square"}},
    {"color1", "Color 1", 0, 9, 1, 5, COLOR_NAMES},
    {"color2", "Color 2", 0, 9, 1, 0, COLOR_NAMES},
    {"count", "Count", 1, 40, 1, 10, {}},
    {"size", "Size %", 20, 300, 10, 100, {}},
    {"speed", "Speed %", 0, 300, 20, 100, {}},
    {"life", "Life", 1, 20, 1, 5, {}},
    {"gravity", "Gravity", -300, 300, 50, 0, {}},
    {"spin", "Spin", 0, 10, 1, 3, {}},
    {"glow", "Glow", 0, 1, 1, 1, {"Off", "On"}}
};

static int opt(char const* key) {
    for (auto const& o : OPTIONS) {
        if (std::string_view(o.key) == key) {
            return std::clamp(Mod::get()->getSavedValue<int>(key, o.def), o.min, o.max);
        }
    }
    return 0;
}

static ccColor3B paletteColor(int index) {
    static ccColor3B const colors[] = {
        {255, 255, 255}, {255, 70, 70}, {255, 150, 50}, {255, 230, 80}, {90, 230, 110},
        {80, 225, 255}, {70, 130, 255}, {175, 110, 255}, {255, 110, 190}
    };
    if (index >= 9) index = static_cast<int>(randf(0.f, 8.99f));
    return colors[index];
}

// ---------- Mod settings ----------
static std::string styleSetting() {
    return Mod::get()->getSettingValue<std::string>("style");
}

static float sizeSetting() {
    return static_cast<float>(Mod::get()->getSettingValue<double>("size"));
}

// ---------- Effect layer ----------
enum class Kind { Dot, Triangle, Square, Diamond, Sparkle, Ring, Arcs, Flash, Line };

struct Particle {
    Kind kind;
    CCPoint pos, vel, end;
    float life, maxLife, radius, angle, spin, gravity;
    ccColor3B color;
    bool glow, hollow;
    int sides;
};

class TouchFXLayer : public CCNode {
    std::vector<Particle> m_particles;
    CCDrawNode* m_normal = nullptr;
    CCDrawNode* m_glow = nullptr;

    bool init() override {
        if (!CCNode::init()) return false;
        m_normal = CCDrawNode::create();
        m_normal->setBlendFunc({GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA});
        m_glow = CCDrawNode::create();
        m_glow->setBlendFunc({GL_SRC_ALPHA, GL_ONE});
        this->addChild(m_normal);
        this->addChild(m_glow);
        this->scheduleUpdate();
        return true;
    }

    // Returns the new particle so the caller can tweak it
    Particle& add(Kind kind, CCPoint pos, float life, float radius, ccColor3B color) {
        if (m_particles.size() >= 700) m_particles.erase(m_particles.begin());
        radius *= sizeSetting();
        m_particles.push_back({kind, pos, {0, 0}, pos, life, life, radius,
                               randf(0.f, TAU), 0.f, 0.f, color, false, false, 32});
        return m_particles.back();
    }

    void fling(Particle& p, float speed, float spin) {
        float dir = randf(0.f, TAU);
        p.vel = polar({0, 0}, dir, speed);
        p.spin = randf(-spin, spin);
    }

    void arc(CCDrawNode* node, CCPoint c, float r, float from, float sweep,
             int segments, float width, ccColor4F color) {
        for (int i = 0; i < segments; i++) {
            node->drawSegment(
                polar(c, from + sweep * i / segments, r),
                polar(c, from + sweep * (i + 1) / segments, r),
                width, color
            );
        }
    }

    void shape(CCDrawNode* node, Particle const& p, int n, float r, float inner,
               float angle, ccColor4F color) {
        CCPoint v[4];
        for (int i = 0; i < n; i++) {
            v[i] = polar(p.pos, angle + TAU * i / n, i % 2 ? inner : r);
        }
        if (p.hollow) {
            for (int i = 0; i < n; i++) node->drawSegment(v[i], v[(i + 1) % n], 0.8f, color);
        } else {
            node->drawPolygon(v, n, color, 0.f, color);
        }
    }

    void update(float dt) override {
        m_normal->clear();
        m_glow->clear();

        for (auto& p : m_particles) {
            p.life -= dt;
            if (p.life <= 0.f) continue;

            float t = p.life / p.maxLife;        // 1 -> 0
            float out = 1.f - t * t * t;         // fast start, slow end
            p.vel.y -= p.gravity * dt;
            p.pos = p.pos + p.vel * dt;
            p.vel = p.vel * std::pow(0.04f, dt);
            p.angle += p.spin * dt;

            float alpha = std::min(1.f, t * 1.6f);
            ccColor4F c{p.color.r / 255.f, p.color.g / 255.f, p.color.b / 255.f, alpha};
            auto node = p.glow ? m_glow : m_normal;
            float r = p.radius * (0.4f + 0.6f * t);

            switch (p.kind) {
                case Kind::Dot: node->drawDot(p.pos, r, c); break;
                case Kind::Triangle: this->shape(node, p, 3, r, r, p.angle, c); break;
                case Kind::Square: this->shape(node, p, 4, r, r, p.angle, c); break;
                case Kind::Diamond: this->shape(node, p, 4, r * 1.3f, r * 0.7f, p.angle, c); break;
                case Kind::Sparkle:
                    this->shape(node, p, 4, r * 1.8f, r * 0.25f, 0.f, c);
                    this->shape(node, p, 4, r * 1.8f, r * 0.25f, TAU / 4, c);
                    break;
                case Kind::Ring:
                    this->arc(node, p.pos, p.radius * out, p.angle, TAU, p.sides, 1.4f * t, c);
                    break;
                case Kind::Arcs:
                    for (int i = 0; i < 3; i++) {
                        this->arc(node, p.pos, p.radius * out, p.angle + TAU * i / 3,
                                  TAU / 4.5f, 8, 2.2f * t, c);
                    }
                    break;
                case Kind::Flash:
                    c.a = t * t * 0.55f;
                    node->drawDot(p.pos, p.radius * (0.35f + 0.65f * out), c);
                    break;
                case Kind::Line:
                    node->drawSegment(p.pos, p.end, p.radius * t, c);
                    break;
            }
        }
        std::erase_if(m_particles, [](Particle const& p) { return p.life <= 0.f; });
    }

    // Classic: the first version, uses the color and count settings
    void burstClassic(CCPoint pos) {
        auto color = Mod::get()->getSettingValue<ccColor3B>("color");
        int count = static_cast<int>(Mod::get()->getSettingValue<int64_t>("count"));
        this->add(Kind::Ring, pos, .35f, 22.f, color).glow = true;
        for (int i = 0; i < count; i++) {
            auto& p = this->add(Kind::Dot, pos, randf(.25f, .55f), randf(1.5f, 3.5f), color);
            this->fling(p, randf(60.f, 170.f), 0.f);
            p.glow = true;
        }
    }

    // Blue Archive style: blue flash, spinning broken ring, small flickering triangles
    void burstArchive(CCPoint pos) {
        this->add(Kind::Flash, pos, .25f, 19.f, {100, 200, 255});
        this->add(Kind::Ring, pos, .35f, 23.f, {215, 245, 255});
        this->add(Kind::Arcs, pos, .45f, 30.f, {70, 180, 255}).spin = 7.f;
        static ccColor3B const colors[] = {{255, 255, 255}, {120, 220, 255}, {40, 150, 255}};
        for (int i = 0; i < 6; i++) {
            auto& p = this->add(Kind::Triangle, pos, randf(.35f, .6f), randf(3.5f, 6.f), colors[i % 3]);
            this->fling(p, randf(100.f, 190.f), 8.f);
            p.hollow = i % 3 == 0;
        }
    }

    // Project Sekai style: white flash, thin double ring, pastel triangles
    void burstSekai(CCPoint pos) {
        this->add(Kind::Flash, pos, .22f, 16.f, {255, 255, 255});
        this->add(Kind::Ring, pos, .4f, 27.f, {255, 255, 255});
        this->add(Kind::Ring, pos, .55f, 35.f, {110, 240, 225});
        static ccColor3B const colors[] = {
            {60, 230, 215}, {255, 120, 185}, {170, 140, 255}, {255, 220, 100}
        };
        for (int i = 0; i < 9; i++) {
            auto& p = this->add(Kind::Triangle, pos, randf(.45f, .75f), randf(3.f, 8.f), colors[i % 4]);
            this->fling(p, randf(70.f, 170.f), 4.f);
            p.hollow = i % 2 == 0;
        }
    }

    void burstCustom(CCPoint pos) {
        float size = opt("size") / 100.f;
        float speed = opt("speed") / 100.f;
        float life = opt("life") / 10.f;
        bool glow = opt("glow") == 1;

        if (int ring = opt("ring")) {
            auto& p = this->add(Kind::Ring, pos, life, 28.f * size, paletteColor(opt("color1")));
            p.sides = ring == 1 ? 32 : ring + 1; // 3 = triangle, 4 = square
            p.angle = TAU / 4;
            p.glow = glow;
        }
        for (int i = 0; i < opt("count"); i++) {
            auto color = paletteColor(opt(i % 2 ? "color2" : "color1"));
            auto& p = this->add(static_cast<Kind>(opt("shape")), pos,
                                life * randf(.7f, 1.3f), randf(3.f, 6.f) * size, color);
            this->fling(p, randf(70.f, 170.f) * speed, static_cast<float>(opt("spin")));
            p.gravity = static_cast<float>(opt("gravity"));
            p.glow = glow;
        }
    }

public:
    CREATE_FUNC(TouchFXLayer);

    // OverlayManager drops its children when textures reload, so look it up each time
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
        auto style = styleSetting();
        if (style == "Classic") this->burstClassic(pos);
        else if (style == "Blue Archive") this->burstArchive(pos);
        else if (style == "Project Sekai") this->burstSekai(pos);
        else this->burstCustom(pos);
    }

    void trail(CCPoint from, CCPoint to) {
        if (!Mod::get()->getSettingValue<bool>("trail")) return;
        auto style = styleSetting();
        if (style == "Classic") {
            auto color = Mod::get()->getSettingValue<ccColor3B>("color");
            auto& p = this->add(Kind::Dot, to, .3f, randf(1.5f, 3.f), color);
            this->fling(p, randf(10.f, 35.f), 0.f);
            p.glow = true;
        } else if (style == "Blue Archive") {
            this->add(Kind::Line, from, .22f, 3.5f, {80, 190, 255}).end = to;
            if (randf(0.f, 1.f) < .35f) {
                auto& p = this->add(Kind::Triangle, to, .35f, randf(2.5f, 4.f), {190, 235, 255});
                this->fling(p, randf(20.f, 60.f), 8.f);
            }
        } else if (style == "Project Sekai") {
            static ccColor3B const colors[] = {{60, 230, 215}, {255, 120, 185}, {170, 140, 255}};
            auto color = colors[static_cast<int>(randf(0.f, 2.99f))];
            auto& p = this->add(Kind::Triangle, to, .4f, randf(2.5f, 5.f), color);
            this->fling(p, randf(15.f, 50.f), 4.f);
        } else {
            auto& p = this->add(static_cast<Kind>(opt("shape")), to, .3f,
                                randf(2.f, 4.f) * opt("size") / 100.f, paletteColor(opt("color1")));
            this->fling(p, randf(10.f, 35.f), static_cast<float>(opt("spin")));
            p.glow = opt("glow") == 1;
        }
    }
};

// ---------- Editor window ----------
class FXPopup : public geode::Popup {
    std::vector<CCLabelBMFont*> m_values;

    bool init() {
        if (!Popup::init(430.f, 270.f)) return false;
        this->setTitle("Touch Effects Creator");

        for (int i = 0; i < static_cast<int>(OPTIONS.size()); i++) {
            int col = i / 6;
            int row = i % 6;
            this->addRow(i, 12.f + col * 210.f, 200.f - row * 32.f);
        }
        this->refresh();
        return true;
    }

    void text(char const* str, CCPoint pos, float anchorX) {
        auto label = CCLabelBMFont::create(str, "goldFont.fnt");
        label->setScale(.45f);
        label->setAnchorPoint({anchorX, .5f});
        label->setPosition(pos);
        m_mainLayer->addChild(label);
    }

    void arrow(int index, int dir, CCPoint pos) {
        auto sprite = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        sprite->setScale(.4f);
        sprite->setFlipX(dir > 0);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(FXPopup::onStep));
        button->setTag(index * 2 + (dir > 0 ? 1 : 0));
        button->setPosition(pos);
        m_buttonMenu->addChild(button);
    }

    void addRow(int index, float x, float y) {
        this->text(OPTIONS[index].label, {x, y}, 0.f);
        this->arrow(index, -1, {x + 90.f, y});
        auto value = CCLabelBMFont::create("", "bigFont.fnt");
        value->setPosition({x + 136.f, y});
        m_mainLayer->addChild(value);
        m_values.push_back(value);
        this->arrow(index, 1, {x + 182.f, y});
    }

    void onStep(CCObject* sender) {
        int tag = sender->getTag();
        int index = tag / 2;
        auto const& o = OPTIONS[index];
        int value = opt(o.key) + (tag % 2 ? o.step : -o.step);

        // named choices wrap around, numbers stop at the limits
        if (!o.names.empty()) {
            if (value > o.max) value = o.min;
            if (value < o.min) value = o.max;
        }
        Mod::get()->setSavedValue<int>(o.key, std::clamp(value, o.min, o.max));
        Mod::get()->setSettingValue<std::string>("style", "Custom"); // editing = Custom
        this->refresh();
    }

    void refresh() {
        for (int i = 0; i < static_cast<int>(m_values.size()); i++) {
            auto const& o = OPTIONS[i];
            int v = opt(o.key);
            std::string str = !o.names.empty() ? std::string(o.names[v])
                : std::string_view(o.key) == "life" ? fmt::format("{:.1f}s", v / 10.f)
                : fmt::format("{}", v);
            m_values[i]->setString(str.c_str());
            m_values[i]->limitLabelWidth(70.f, .4f, .1f);
        }
    }

public:
    static FXPopup* create() {
        auto popup = new FXPopup;
        if (popup->init()) {
            popup->autorelease();
            return popup;
        }
        delete popup;
        return nullptr;
    }
};

// ---------- "Open" button inside the mod settings ----------
class OpenEditorSetting : public SettingV3 {
public:
    static Result<std::shared_ptr<SettingV3>> parse(
        std::string const& key, std::string const& modID, matjson::Value const& json
    ) {
        auto res = std::make_shared<OpenEditorSetting>();
        auto root = checkJson(json, "OpenEditorSetting");
        res->init(key, modID, root);
        res->parseNameAndDescription(root);
        res->parseEnableIf(root);
        root.checkUnknownKeys();
        return root.ok(std::static_pointer_cast<SettingV3>(res));
    }

    bool load(matjson::Value const& json) override { return true; }
    bool save(matjson::Value& json) const override { return true; }
    bool isDefaultValue() const override { return true; }
    void reset() override {}
    SettingNodeV3* createNode(float width) override;
};

class OpenEditorNode : public SettingNodeV3 {
protected:
    bool init(std::shared_ptr<OpenEditorSetting> setting, float width) {
        if (!SettingNodeV3::init(setting, width)) return false;

        auto sprite = ButtonSprite::create("Open", "goldFont.fnt", "GJ_button_01.png", .8f);
        sprite->setScale(.5f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(OpenEditorNode::onOpen)
        );
        this->getButtonMenu()->addChildAtPosition(button, Anchor::Center);
        this->getButtonMenu()->setContentWidth(60);
        this->getButtonMenu()->updateLayout();
        this->updateState(nullptr);
        return true;
    }

    void onOpen(CCObject*) {
        FXPopup::create()->show();
    }

    void onCommit() override {}
    void onResetToDefault() override {}

public:
    static OpenEditorNode* create(std::shared_ptr<OpenEditorSetting> setting, float width) {
        auto ret = new OpenEditorNode();
        if (ret->init(setting, width)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool hasUncommittedChanges() const override { return false; }
    bool hasNonDefaultValue() const override { return false; }
};

SettingNodeV3* OpenEditorSetting::createNode(float width) {
    return OpenEditorNode::create(
        std::static_pointer_cast<OpenEditorSetting>(shared_from_this()), width
    );
}

$on_mod(Loaded) {
    (void)Mod::get()->registerCustomSettingType("open-editor", &OpenEditorSetting::parse);
}

// ---------- Hooks ----------
class $modify(FXMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        auto sprite = ButtonSprite::create("FX");
        sprite->setScale(.7f);
        auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(FXMenuLayer::onFX));
        button->setPosition({30.f, CCDirector::get()->getWinSize().height / 2});
        menu->addChild(button);
        this->addChild(menu, 10);
        return true;
    }

    void onFX(CCObject*) {
        FXPopup::create()->show();
    }
};

class $modify(CCTouchDispatcher) {
    void touches(CCSet* set, CCEvent* event, unsigned int type) {
        if (set && (type == CCTOUCHBEGAN || type == CCTOUCHMOVED)) {
            auto fx = TouchFXLayer::get();
            for (auto it = set->begin(); it != set->end(); ++it) {
                auto touch = static_cast<CCTouch*>(*it);
                if (type == CCTOUCHBEGAN) fx->burst(touch->getLocation());
                else fx->trail(touch->getPreviousLocation(), touch->getLocation());
            }
        }
        CCTouchDispatcher::touches(set, event, type);
    }
};
