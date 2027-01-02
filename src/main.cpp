#include <Geode/Geode.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/OverlayManager.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/ui/ColorPickPopup.hpp>
#include <map>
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

// ---------- Custom effect parameters ----------
struct Option {
    char const* key;
    char const* label;
    int page, min, max, def; // page 0 = Motion, 1 = Visual
    std::vector<char const*> names;
};

static std::vector<Option> const OPTIONS = {
    {"count", "Particles", 0, 1, 60, 12, {}},
    {"life", "Lifetime (x0.1s)", 0, 1, 20, 5, {}},
    {"lifevar", "Lifetime +-", 0, 0, 10, 1, {}},
    {"speed", "Speed", 0, 0, 400, 130, {}},
    {"speedvar", "Speed +-", 0, 0, 200, 50, {}},
    {"angle", "Angle", 0, -180, 180, 90, {}},
    {"anglevar", "Angle +-", 0, 0, 180, 180, {}},
    {"gravx", "Gravity X", 0, -400, 400, 0, {}},
    {"gravy", "Gravity Y", 0, -400, 400, 0, {}},
    {"posvar", "Position +-", 0, 0, 50, 0, {}},
    {"friction", "Friction", 0, 0, 10, 3, {}},
    {"size", "Start size", 1, 1, 20, 5, {}},
    {"sizevar", "Size +-", 1, 0, 10, 2, {}},
    {"endsize", "End size", 1, 0, 20, 2, {}},
    {"opacity", "Opacity %", 1, 5, 100, 100, {}},
    {"spin", "Spin", 1, 0, 15, 3, {}},
    {"shape", "Shape", 1, 0, 4, 1, {"Dot", "Triangle", "Square", "Diamond", "Sparkle"}},
    {"rgb1", "Color 1", 1, 0, 0xFFFFFF, 0x50E1FF, {}},
    {"rgb2", "Color 2", 1, 0, 0xFFFFFF, 0xFFFFFF, {}},
    {"rainbow", "Rainbow", 1, 0, 1, 0, {"Off", "On"}},
    {"ring", "Ring", 1, 0, 3, 1, {"None", "Circle", "Triangle", "Square"}},
    {"glow", "Glow", 1, 0, 1, 1, {"Off", "On"}},
    {"trail", "Trail", 1, 0, 1, 1, {"Off", "On"}}
};

static std::string savedKey(char const* key) {
    return std::string("c-") + key;
}

static std::map<std::string, int> s_draft; // unsaved editor changes

static int opt(char const* key) {
    if (auto it = s_draft.find(key); it != s_draft.end()) return it->second;
    for (auto const& o : OPTIONS) {
        if (std::string_view(o.key) == key) {
            return std::clamp(Mod::get()->getSavedValue<int>(savedKey(key), o.def), o.min, o.max);
        }
    }
    return 0;
}

static void setOpt(Option const& o, int value) {
    s_draft[o.key] = std::clamp(value, o.min, o.max);
}

static ccColor3B toColor(int rgb) {
    return {static_cast<GLubyte>(rgb >> 16), static_cast<GLubyte>((rgb >> 8) & 255), static_cast<GLubyte>(rgb & 255)};
}

static ccColor3B particleColor(char const* key) {
    if (opt("rainbow") == 1) {
        static int const colors[] = {0xFF4646, 0xFF9632, 0xFFE650, 0x5AE66E, 0x50E1FF, 0x4682FF, 0xAF6EFF, 0xFF6EBE};
        return toColor(colors[static_cast<int>(randf(0.f, 7.99f))]);
    }
    return toColor(opt(key));
}

enum class Kind { Dot, Triangle, Square, Diamond, Sparkle, Ring, Arcs, Flash, Line };

struct Particle {
    Kind kind;
    CCPoint pos, vel, end;
    float life, maxLife, radius, angle, spin, gravity;
    ccColor3B color;
    bool glow, hollow;
    int sides;
    float endRadius, opacity = 1.f, drag = 3.2f;
    CCPoint gravity2 = {0, 0};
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
        m_particles.push_back({kind, pos, {0, 0}, pos, life, life, radius,
                               randf(0.f, TAU), 0.f, 0.f, color, false, false, 32, radius * .4f});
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
            p.vel = p.vel + p.gravity2 * dt;
            p.pos = p.pos + p.vel * dt;
            p.vel = p.vel * std::exp(-p.drag * dt);
            p.angle += p.spin * dt;

            float alpha = std::min(1.f, t * 1.6f) * p.opacity;
            ccColor4F c{p.color.r / 255.f, p.color.g / 255.f, p.color.b / 255.f, alpha};
            auto node = p.glow ? m_glow : m_normal;
            float r = p.endRadius + (p.radius - p.endRadius) * t;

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

public:
    // One custom particle using every editor parameter
    void emit(CCPoint pos, ccColor3B color, float scale) {
        auto vary = [](char const* key) { float v = opt(key); return randf(-v, v); };
        float life = std::max(.1f, (opt("life") + vary("lifevar")) / 10.f) * scale;
        float size = std::max(.5f, opt("size") + vary("sizevar"));
        CCPoint start{pos.x + vary("posvar"), pos.y + vary("posvar")};

        auto& p = this->add(static_cast<Kind>(opt("shape")), start, life, size, color);
        float dir = (opt("angle") + vary("anglevar")) * TAU / 360.f;
        p.vel = polar({0, 0}, dir, std::max(0.f, opt("speed") + vary("speedvar")) * scale);
        p.gravity2 = CCPoint(static_cast<float>(opt("gravx")), static_cast<float>(opt("gravy")));
        p.drag = static_cast<float>(opt("friction"));
        p.spin = randf(-opt("spin"), opt("spin"));
        p.endRadius = static_cast<float>(opt("endsize"));
        p.opacity = opt("opacity") / 100.f;
        p.glow = opt("glow") == 1;
    }

    void burstCustom(CCPoint pos) {
        if (int ring = opt("ring")) {
            auto& p = this->add(Kind::Ring, pos, opt("life") / 10.f, 28.f, particleColor("rgb1"));
            p.sides = ring == 1 ? 32 : ring + 1;
            p.angle = TAU / 4;
            p.opacity = opt("opacity") / 100.f;
            p.glow = opt("glow") == 1;
        }
        for (int i = 0; i < opt("count"); i++) {
            this->emit(pos, particleColor(i % 2 ? "rgb2" : "rgb1"), 1.f);
        }
    }

    void trailCustom(CCPoint to) {
        if (opt("trail") == 1) this->emit(to, particleColor("rgb1"), .6f);
    }

    void burst(CCPoint pos) {
        if (Mod::get()->getSettingValue<bool>("custom-enabled")) this->burstCustom(pos);
        else if (Mod::get()->getSettingValue<std::string>("style") == "Project Sekai") this->burstSekai(pos);
        else this->burstArchive(pos);
    }

    void trail(CCPoint from, CCPoint to) {
        if (Mod::get()->getSettingValue<bool>("custom-enabled")) {
            this->trailCustom(to);
            return;
        }
        if (!Mod::get()->getSettingValue<bool>("trail")) return;
        if (Mod::get()->getSettingValue<std::string>("style") == "Project Sekai") {
            static ccColor3B const colors[] = {{60, 230, 215}, {255, 120, 185}, {170, 140, 255}};
            auto color = colors[static_cast<int>(randf(0.f, 2.99f))];
            auto& p = this->add(Kind::Triangle, to, .4f, randf(2.5f, 5.f), color);
            this->fling(p, randf(15.f, 50.f), 4.f);
        } else {
            this->add(Kind::Line, from, .22f, 3.5f, {80, 190, 255}).end = to;
            if (randf(0.f, 1.f) < .35f) {
                auto& p = this->add(Kind::Triangle, to, .35f, randf(2.5f, 4.f), {190, 235, 255});
                this->fling(p, randf(20.f, 60.f), 8.f);
            }
        }
    }
};

// ---------- Editor window ----------
class FXPopup : public geode::Popup {
    CCNode* m_page = nullptr;
    TouchFXLayer* m_preview = nullptr;
    std::vector<CCLabelBMFont*> m_values;
    async::TaskHolder<file::PickResult> m_picker;
    int m_tab = 0;
    float m_orbit = 0.f, m_timer = 0.f;

    bool init() {
        if (!Popup::init(460.f, 290.f)) return false;
        this->setTitle("Effect Creator");

        // black preview board
        auto board = CCLayerColor::create({0, 0, 0, 255}, 150.f, 190.f);
        board->setPosition({12.f, 52.f});
        m_mainLayer->addChild(board);
        auto stencil = CCDrawNode::create();
        CCPoint rect[4] = {{12.f, 52.f}, {162.f, 52.f}, {162.f, 242.f}, {12.f, 242.f}};
        stencil->drawPolygon(rect, 4, {1, 1, 1, 1}, 0.f, {1, 1, 1, 1});
        auto clip = CCClippingNode::create(stencil);
        m_preview = TouchFXLayer::create();
        clip->addChild(m_preview);
        m_mainLayer->addChild(clip);

        m_page = CCNode::create();
        m_mainLayer->addChild(m_page);

        this->button("Motion", {230.f, 246.f}, menu_selector(FXPopup::onMotion));
        this->button("Visual", {310.f, 246.f}, menu_selector(FXPopup::onVisual));
        this->button("Done", {410.f, 246.f}, menu_selector(FXPopup::onDone));
        this->button("Import", {36.f, 28.f}, menu_selector(FXPopup::onImport));
        this->button("Export", {90.f, 28.f}, menu_selector(FXPopup::onExport));
        this->button("Reset", {142.f, 28.f}, menu_selector(FXPopup::onReset));

        this->rebuild();
        this->scheduleUpdate();
        s_open = this;
        return true;
    }

    void button(char const* text, CCPoint pos, SEL_MenuHandler handler) {
        auto sprite = ButtonSprite::create(text);
        sprite->setScale(.45f);
        auto item = CCMenuItemSpriteExtra::create(sprite, this, handler);
        item->setPosition(pos);
        m_buttonMenu->addChild(item);
    }

    static std::string valueText(Option const& o) {
        int v = opt(o.key);
        return o.names.empty() ? fmt::format("{}", v) : std::string(o.names[v]);
    }

    void rebuild() {
        m_page->removeAllChildren();
        m_values.assign(OPTIONS.size(), nullptr);
        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        m_page->addChild(menu);

        int row = 0;
        for (int i = 0; i < static_cast<int>(OPTIONS.size()); i++) {
            auto const& o = OPTIONS[i];
            if (o.page != m_tab) continue;
            float y = 224.f - row++ * 18.f;

            auto label = CCLabelBMFont::create(o.label, "goldFont.fnt");
            label->setAnchorPoint({0.f, .5f});
            label->setPosition({172.f, y});
            label->limitLabelWidth(90.f, .4f, .1f);
            m_page->addChild(label);

            if (o.max == 0xFFFFFF) { // color swatch opens the picker
                auto swatch = ColorChannelSprite::create();
                swatch->setColor(toColor(opt(o.key)));
                swatch->setScale(.4f);
                auto item = CCMenuItemSpriteExtra::create(swatch, this, menu_selector(FXPopup::onColor));
                item->setTag(i);
                item->setPosition({375.f, y});
                menu->addChild(item);
                continue;
            }

            bool named = !o.names.empty();
            auto value = CCLabelBMFont::create(valueText(o).c_str(), "bigFont.fnt");
            value->setPosition({named ? 375.f : 290.f, y});
            value->limitLabelWidth(70.f, .35f, .1f);
            m_page->addChild(value);
            m_values[i] = value;

            if (named) {
                for (int dir : {-1, 1}) {
                    auto sprite = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
                    sprite->setScale(.3f);
                    sprite->setFlipX(dir > 0);
                    auto arrow = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(FXPopup::onArrow));
                    arrow->setTag(i * 2 + (dir > 0));
                    arrow->setPosition({375.f + dir * 52.f, y});
                    menu->addChild(arrow);
                }
            } else {
                auto slider = Slider::create(this, menu_selector(FXPopup::onSlider), .55f);
                slider->setPosition({375.f, y});
                slider->setValue(static_cast<float>(opt(o.key) - o.min) / (o.max - o.min));
                slider->getThumb()->setTag(i);
                m_page->addChild(slider);
            }
        }
    }

    void onColor(CCObject* sender) {
        int i = sender->getTag();
        auto picker = ColorPickPopup::create(toColor(opt(OPTIONS[i].key)));
        picker->setCallback([self = Ref(this), i](ccColor4B const& c) {
            setOpt(OPTIONS[i], (c.r << 16) | (c.g << 8) | c.b);
            self->rebuild();
        });
        picker->show();
    }

    void onDone(CCObject*) {
        createQuickPopup("Done", "Save your changes?", "Discard", "Confirm",
            [self = Ref(this)](FLAlertLayer*, bool confirm) {
                if (confirm) {
                    for (auto const& [key, value] : s_draft) {
                        Mod::get()->setSavedValue<int>(savedKey(key.c_str()), value);
                    }
                }
                s_draft.clear();
                self->onClose(nullptr);
            });
    }

    void updateValue(int i) {
        m_values[i]->setString(valueText(OPTIONS[i]).c_str());
        m_values[i]->limitLabelWidth(70.f, .35f, .1f);
    }

    void onSlider(CCObject* sender) {
        auto thumb = static_cast<SliderThumb*>(sender);
        int i = thumb->getTag();
        auto const& o = OPTIONS[i];
        setOpt(o, o.min + static_cast<int>(std::round(thumb->getValue() * (o.max - o.min))));
        this->updateValue(i);
    }

    void onArrow(CCObject* sender) {
        int i = sender->getTag() / 2;
        auto const& o = OPTIONS[i];
        int v = opt(o.key) + (sender->getTag() % 2 ? 1 : -1);
        if (v > o.max) v = o.min;
        if (v < o.min) v = o.max;
        setOpt(o, v);
        this->updateValue(i);
    }

    void onMotion(CCObject*) { m_tab = 0; this->rebuild(); }
    void onVisual(CCObject*) { m_tab = 1; this->rebuild(); }

    void onReset(CCObject*) {
        for (auto const& o : OPTIONS) setOpt(o, o.def);
        this->rebuild();
    }

    static file::FilePickOptions pickOptions() {
        file::FilePickOptions options;
        options.filters.push_back({"Touch effect (JSON)", {"*.json"}});
        return options;
    }

    void onExport(CCObject*) {
        auto options = pickOptions();
        options.defaultPath = "touch-effect.json";
        m_picker.spawn(file::pick(file::PickMode::SaveFile, options), [](file::PickResult result) {
            if (result.isErr()) return;
            auto path = result.unwrap();
            if (!path) return;
            auto json = matjson::Value::object();
            for (auto const& o : OPTIONS) json[o.key] = opt(o.key);
            bool ok = file::writeString(*path, json.dump()).isOk();
            Notification::create(ok ? "Exported" : "Export failed",
                ok ? NotificationIcon::Success : NotificationIcon::Error)->show();
        });
    }

    void onImport(CCObject*) {
        m_picker.spawn(file::pick(file::PickMode::OpenFile, pickOptions()), [this](file::PickResult result) {
            if (result.isErr()) return;
            auto path = result.unwrap();
            if (!path) return;
            auto json = file::readJson(*path);
            if (json.isErr() || !json.unwrap().contains("shape")) {
                Notification::create("Not an effect file", NotificationIcon::Error)->show();
                return;
            }
            auto data = json.unwrap();
            for (auto const& o : OPTIONS) {
                setOpt(o, static_cast<int>(data[o.key].asInt().unwrapOr(o.def)));
            }
            this->rebuild();
            Notification::create("Imported", NotificationIcon::Success)->show();
        });
    }

    // auto preview: a point circling the board
    void update(float dt) override {
        auto point = [this] { return polar({87.f, 147.f}, m_orbit, 45.f); };
        m_orbit += dt * 2.5f;
        m_timer -= dt;
        m_preview->trailCustom(point());
        if (m_timer <= 0.f) {
            m_timer = .6f;
            m_preview->burstCustom(point());
        }
    }

public:
    static inline FXPopup* s_open = nullptr;

    ~FXPopup() override {
        s_open = nullptr;
        s_draft.clear(); // closing with X discards
    }

    void previewTouch(CCPoint world) {
        auto pos = m_preview->convertToNodeSpace(world);
        if (pos.x >= 12.f && pos.x <= 162.f && pos.y >= 52.f && pos.y <= 242.f) {
            m_preview->burstCustom(pos);
        }
    }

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

        m_notice = setting->getKey() == "fanmade-notice";
        m_warning = CCLabelBMFont::create(
            m_notice ? "Turn off Custom > Enabled to use" : "Turn on Enabled first", "bigFont.fnt");
        m_warning->setColor({255, 70, 70});
        m_warning->limitLabelWidth(m_notice ? width * .8f : width * .3f, .35f, .1f);
        m_warning->setPosition({width * (m_notice ? .5f : .6f), this->getContentSize().height / 2});
        this->addChild(m_warning);
        this->scheduleUpdate();
        this->update(0.f);
        if (m_notice) {
            this->updateState(nullptr);
            return true;
        }

        auto sprite = ButtonSprite::create("View", "goldFont.fnt", "GJ_button_01.png", .8f);
        sprite->setScale(.6f);
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(OpenEditorNode::onOpen)
        );
        this->getButtonMenu()->addChildAtPosition(button, Anchor::Center);
        m_button = button;
        s_button = button;
        this->getButtonMenu()->setContentWidth(60);
        this->getButtonMenu()->updateLayout();
        this->updateState(nullptr);
        return true;
    }

    void onOpen(CCObject*) {
        openEditor();
    }

    void update(float) override {
        bool custom = Mod::get()->getSettingValue<bool>("custom-enabled");
        m_warning->setVisible(m_notice ? custom : !custom);
    }

    void onCommit() override {}
    void onResetToDefault() override {}

public:
    static inline CCMenuItemSpriteExtra* s_button = nullptr;

    ~OpenEditorNode() override {
        if (s_button == m_button) s_button = nullptr;
    }

    static void openEditor() {
        queueInMainThread([] {
            if (!FXPopup::s_open && Mod::get()->getSettingValue<bool>("custom-enabled")) {
                FXPopup::create()->show();
            }
        });
    }

    // Is this screen point on the visible View button?
    static bool hitsButton(CCPoint world) {
        if (!s_button || !s_button->isRunning()) return false;
        for (CCNode* node = s_button; node; node = node->getParent()) {
            if (!node->isVisible()) return false;
            if (node->getID() == "settings-list") { // ignore rows scrolled out of view
                auto p = node->convertToNodeSpace(world);
                auto size = node->getContentSize();
                if (p.x < 0 || p.y < 0 || p.x > size.width || p.y > size.height) return false;
            }
        }
        auto p = s_button->convertToNodeSpace(world);
        auto size = s_button->getContentSize();
        return p.x >= 0 && p.y >= 0 && p.x <= size.width && p.y <= size.height;
    }

private:
    CCMenuItemSpriteExtra* m_button = nullptr;
    CCLabelBMFont* m_warning = nullptr;
    bool m_notice = false;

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

class $modify(CCTouchDispatcher) {
    void touches(CCSet* set, CCEvent* event, unsigned int type) {
        // Bounce the View button ourselves
        static bool pressed = false;
        if (set && !FXPopup::s_open && OpenEditorNode::s_button) {
            for (auto it = set->begin(); it != set->end(); ++it) {
                auto pos = static_cast<CCTouch*>(*it)->getLocation();
                if (type == CCTOUCHBEGAN && OpenEditorNode::hitsButton(pos)) {
                    pressed = true;
                    OpenEditorNode::s_button->selected();
                } else if (pressed && (type == CCTOUCHENDED || type == CCTOUCHCANCELLED)) {
                    pressed = false;
                    OpenEditorNode::s_button->unselected();
                }
            }
        }
        // The settings menu may not receive the tap, so detect it here too
        if (set && type == CCTOUCHENDED && !FXPopup::s_open) {
            for (auto it = set->begin(); it != set->end(); ++it) {
                auto touch = static_cast<CCTouch*>(*it);
                auto start = touch->getStartLocation();
                auto end = touch->getLocation();
                if (ccpDistance(start, end) < 10.f && // a tap, not a scroll
                    OpenEditorNode::hitsButton(start) && OpenEditorNode::hitsButton(end)) {
                    OpenEditorNode::openEditor();
                }
            }
        }
        if (set && (type == CCTOUCHBEGAN || type == CCTOUCHMOVED)) {
            for (auto it = set->begin(); it != set->end(); ++it) {
                auto touch = static_cast<CCTouch*>(*it);
                if (FXPopup::s_open) { // editor open: only the preview reacts
                    if (type == CCTOUCHBEGAN) FXPopup::s_open->previewTouch(touch->getLocation());
                } else if (type == CCTOUCHBEGAN) {
                    TouchFXLayer::get()->burst(touch->getLocation());
                } else {
                    TouchFXLayer::get()->trail(touch->getPreviousLocation(), touch->getLocation());
                }
            }
        }
        CCTouchDispatcher::touches(set, event, type);
    }
};
