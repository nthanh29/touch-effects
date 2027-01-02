#include <Geode/Geode.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <Geode/loader/SettingV3.hpp>
#include <Geode/ui/OverlayManager.hpp>
#include <Geode/utils/async.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/ui/ColorPickPopup.hpp>
#include <map>
#include <Geode/utils/web.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <atomic>
#include <chrono>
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
static char const* infoText(std::string_view key) {
    static std::map<std::string_view, char const*> const texts = {
        {"count", "Particles spawned on each tap."},
        {"life", "How long a particle lasts (x0.1 seconds)."},
        {"lifevar", "Random difference added to the lifetime."},
        {"speed", "How fast particles fly out."},
        {"speedvar", "Random difference added to the speed."},
        {"angle", "Main flying direction. 90 is up."},
        {"anglevar", "Spread around the angle. 180 is all directions."},
        {"gravx", "Pulls particles left (-) or right (+)."},
        {"gravy", "Pulls particles down (-) or up (+)."},
        {"posvar", "Random offset from the touch point."},
        {"friction", "How quickly particles slow down."},
        {"size", "Particle size when it appears."},
        {"sizevar", "Random difference added to the size."},
        {"endsize", "Particle size when it disappears."},
        {"opacity", "How solid particles look."},
        {"spin", "How fast particles rotate."},
        {"shape", "Shape of each particle."},
        {"rgb1", "First particle color. Also used by ring and trail."},
        {"rgb2", "Second particle color."},
        {"rainbow", "Random colors instead of Color 1 and 2."},
        {"ring", "Outline that expands from the touch point."},
        {"glow", "Additive blending for a glowing look."},
        {"trail", "Particles follow your finger while dragging."}
    };
    return texts.at(key);
}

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
        this->bigButton("Discard", "GJ_button_06.png", {338.f, 268.f}, menu_selector(FXPopup::onDiscard));
        this->bigButton("Done", "GJ_button_01.png", {414.f, 268.f}, menu_selector(FXPopup::onDone));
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
            label->setPosition({182.f, y});
            label->limitLabelWidth(82.f, .4f, .1f);
            m_page->addChild(label);

            auto icon = CCSprite::createWithSpriteFrameName("GJ_infoIcon_001.png");
            icon->setScale(.35f);
            auto info = CCMenuItemSpriteExtra::create(icon, this, menu_selector(FXPopup::onInfo));
            info->setTag(i);
            info->setPosition({173.f, y});
            menu->addChild(info);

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

    void bigButton(char const* text, char const* bg, CCPoint pos, SEL_MenuHandler handler) {
        auto sprite = ButtonSprite::create(text, "goldFont.fnt", bg, .8f);
        sprite->setScale(.65f);
        auto item = CCMenuItemSpriteExtra::create(sprite, this, handler);
        item->setPosition(pos);
        m_buttonMenu->addChild(item);
    }

    void onInfo(CCObject* sender) {
        auto const& o = OPTIONS[sender->getTag()];
        FLAlertLayer::create(o.label, infoText(o.key), "OK")->show();
    }

    void closeNow() {
        s_draft.clear();
        Popup::onClose(nullptr);
    }

    void ask(char const* title, char const* text, char const* yes, bool save) {
        createQuickPopup(title, text, "Cancel", yes, [self = Ref(this), save](FLAlertLayer*, bool ok) {
            if (!ok) return;
            if (save) {
                for (auto const& [key, value] : s_draft) {
                    Mod::get()->setSavedValue<int>(savedKey(key.c_str()), value);
                }
            }
            self->closeNow();
        });
    }

    void onDone(CCObject*) { this->ask("Done", "Save your changes?", "Confirm", true); }
    void onDiscard(CCObject*) { this->ask("Discard", "Discard your changes?", "Discard", false); }
    void onClose(CCObject*) override { this->ask("Close", "Leave without saving?", "Leave", false); }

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

// ---------- Updater (GitHub releases) ----------
static constexpr char const* RELEASE_URL =
    "https://api.github.com/repos/nthanh29/touch-effects/releases/latest";

class UpdatePopup : public geode::Popup {
    std::string m_url;
    CCLabelBMFont* m_text = nullptr;
    CCLayerColor* m_barBack = nullptr;
    CCLayerColor* m_bar = nullptr;
    CCMenuItemSpriteExtra* m_later = nullptr;
    CCMenuItemSpriteExtra* m_update = nullptr;
    CCMenuItemSpriteExtra* m_restart = nullptr;
    std::shared_ptr<std::atomic<float>> m_progress = std::make_shared<std::atomic<float>>(0.f);
    async::TaskHolder<web::WebResponse> m_download;
    bool m_busy = false;

    CCMenuItemSpriteExtra* addButton(char const* text, char const* bg, float x, SEL_MenuHandler handler) {
        auto sprite = ButtonSprite::create(text, "goldFont.fnt", bg, .8f);
        sprite->setScale(.7f);
        auto item = CCMenuItemSpriteExtra::create(sprite, this, handler);
        item->setPosition({x, 35.f});
        m_buttonMenu->addChild(item);
        return item;
    }

    void say(std::string const& text) {
        m_text->setString(text.c_str());
        m_text->limitLabelWidth(240.f, .45f, .1f);
    }

    bool init(std::string const& url, std::string const& version) {
        if (!Popup::init(270.f, 150.f)) return false;
        m_url = url;
        this->setTitle("Update");
        m_text = CCLabelBMFont::create("", "bigFont.fnt");
        m_text->setPosition({135.f, 95.f});
        m_mainLayer->addChild(m_text);
        this->say("Touch Effects " + version + " is available");

        m_barBack = CCLayerColor::create({0, 0, 0, 150}, 200.f, 10.f);
        m_barBack->setPosition({35.f, 65.f});
        m_bar = CCLayerColor::create({80, 225, 255, 255}, 200.f, 10.f);
        m_bar->setPosition({35.f, 65.f});
        m_bar->setScaleX(0.f);
        m_bar->ignoreAnchorPointForPosition(false);
        m_bar->setAnchorPoint({0.f, 0.f});
        m_barBack->setVisible(false);
        m_mainLayer->addChild(m_barBack);
        m_mainLayer->addChild(m_bar);

        m_later = this->addButton("Later", "GJ_button_04.png", 85.f, menu_selector(UpdatePopup::onLater));
        m_update = this->addButton("Update", "GJ_button_02.png", 185.f, menu_selector(UpdatePopup::onUpdate));
        m_restart = this->addButton("Restart", "GJ_button_01.png", 135.f, menu_selector(UpdatePopup::onRestart));
        m_restart->setVisible(false);
        this->scheduleUpdate();
        s_shown = true;
        return true;
    }

    void onLater(CCObject*) { this->onClose(nullptr); }
    void onRestart(CCObject*) { geode::utils::game::restart(true); }

    void onUpdate(CCObject*) {
        m_busy = true;
        m_later->setVisible(false);
        m_update->setVisible(false);
        m_barBack->setVisible(true);
        m_progress->store(0.f);

        auto req = web::WebRequest();
        req.userAgent("touch-effects");
        req.onProgress([progress = m_progress](web::WebProgress const& p) {
            if (p.downloadTotal() > 0) {
                progress->store(static_cast<float>(p.downloaded()) / p.downloadTotal());
            }
        });
        m_download.spawn(req.get(m_url), [this](web::WebResponse res) {
            m_busy = false;
            if (res.ok() && res.into(Mod::get()->getPackagePath()).isOk()) {
                m_bar->setScaleX(1.f);
                this->say("Done! Restart to apply.");
                m_restart->setVisible(true);
            } else {
                this->say("Download failed, try again");
                m_later->setVisible(true);
                m_update->setVisible(true);
            }
        });
    }

    void update(float) override {
        if (!m_busy) return;
        float value = std::clamp(m_progress->load(), 0.f, 1.f);
        m_bar->setScaleX(value);
        this->say(fmt::format("Downloading... {}%", static_cast<int>(value * 100)));
    }

public:
    static inline bool s_shown = false;

    ~UpdatePopup() override { s_shown = false; }

    static UpdatePopup* create(std::string const& url, std::string const& version) {
        auto popup = new UpdatePopup;
        if (popup->init(url, version)) {
            popup->autorelease();
            return popup;
        }
        delete popup;
        return nullptr;
    }
};

// manual = pressed the button, so always report the result
static void checkForUpdate(bool manual) {
    static auto* task = new async::TaskHolder<web::WebResponse>;
    auto req = web::WebRequest();
    req.userAgent("touch-effects");
    task->spawn(req.get(RELEASE_URL), [manual](web::WebResponse res) {
        auto fail = [manual] {
            if (manual) Notification::create("Could not check for updates", NotificationIcon::Error)->show();
        };
        if (!res.ok()) return fail();
        auto json = res.json();
        if (json.isErr()) return fail();
        auto data = json.unwrap();
        std::string tag = data["tag_name"].asString().unwrapOr("");
        auto remote = VersionInfo::parse(tag);
        if (remote.isErr()) return fail();

        if (remote.unwrap() > Mod::get()->getVersion()) {
            for (auto const& asset : data["assets"]) {
                std::string url = asset["browser_download_url"].asString().unwrapOr("");
                if (url.ends_with(".geode")) {
                    if (!UpdatePopup::s_shown && !PlayLayer::get()) UpdatePopup::create(url, tag)->show();
                    return;
                }
            }
            return fail();
        }
        if (manual) Notification::create("You have the latest version", NotificationIcon::Success)->show();
    });
}

// ---------- Buttons inside the mod settings ----------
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
    CCMenuItemSpriteExtra* m_button = nullptr;
    CCLabelBMFont* m_warning = nullptr;
    bool m_isCreator = false;

protected:
    bool init(std::shared_ptr<OpenEditorSetting> setting, float width) {
        if (!SettingNodeV3::init(setting, width)) return false;
        m_isCreator = setting->getKey() == "creator";

        if (m_isCreator) {
            m_warning = CCLabelBMFont::create("Turn on Enabled first", "bigFont.fnt");
            m_warning->setColor({255, 70, 70});
            m_warning->limitLabelWidth(width * .3f, .35f, .1f);
            m_warning->setPosition({width * .6f, this->getContentSize().height / 2});
            this->addChild(m_warning);
            this->schedule(schedule_selector(OpenEditorNode::refresh), .1f);
            this->refresh(0.f);
        }

        auto sprite = ButtonSprite::create(m_isCreator ? "View" : "Check", "goldFont.fnt", "GJ_button_01.png", .8f);
        sprite->setScale(.6f);
        m_button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(OpenEditorNode::onPress));
        this->getButtonMenu()->addChildAtPosition(m_button, Anchor::Center);
        this->getButtonMenu()->setContentWidth(60);
        this->getButtonMenu()->updateLayout();
        this->updateState(nullptr);
        s_nodes.push_back(this);
        return true;
    }

    void refresh(float) {
        if (m_warning) m_warning->setVisible(!Mod::get()->getSettingValue<bool>("custom-enabled"));
    }

    // called by Geode when settings change, so the red text updates at once
    void updateState(CCNode* invoker) override {
        SettingNodeV3::updateState(invoker);
        this->refresh(0.f);
    }

    void onPress(CCObject*) { this->activate(); }

    void onCommit() override {}
    void onResetToDefault() override {}

public:
    static inline std::vector<OpenEditorNode*> s_nodes;

    ~OpenEditorNode() override { std::erase(s_nodes, this); }

    CCMenuItemSpriteExtra* button() { return m_button; }

    void activate() {
        bool creator = m_isCreator;
        queueInMainThread([creator] {
            static std::chrono::steady_clock::time_point lastCheck; // menu and tap check can both fire
            if (creator) {
                if (!FXPopup::s_open && Mod::get()->getSettingValue<bool>("custom-enabled")) {
                    FXPopup::create()->show();
                }
                return;
            }
            auto now = std::chrono::steady_clock::now();
            if (now - lastCheck < std::chrono::seconds(1)) return;
            lastCheck = now;
            checkForUpdate(true);
        });
    }

    // Is this screen point on the visible button?
    bool hits(CCPoint world) {
        if (!m_button || !m_button->isRunning()) return false;
        for (CCNode* node = m_button; node; node = node->getParent()) {
            if (!node->isVisible()) return false;
            if (node->getID() == "settings-list") { // ignore rows scrolled out of view
                auto p = node->convertToNodeSpace(world);
                auto size = node->getContentSize();
                if (p.x < 0 || p.y < 0 || p.x > size.width || p.y > size.height) return false;
            }
        }
        auto p = m_button->convertToNodeSpace(world);
        auto size = m_button->getContentSize();
        return p.x >= 0 && p.y >= 0 && p.x <= size.width && p.y <= size.height;
    }

    bool hasUncommittedChanges() const override { return false; }
    bool hasNonDefaultValue() const override { return false; }

    static OpenEditorNode* create(std::shared_ptr<OpenEditorSetting> setting, float width) {
        auto ret = new OpenEditorNode();
        if (ret->init(setting, width)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }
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
class $modify(MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        static bool checked = false;
        if (!checked) { // once per game launch
            checked = true;
            checkForUpdate(false);
        }
        return true;
    }
};

class $modify(CCTouchDispatcher) {
    void touches(CCSet* set, CCEvent* event, unsigned int type) {
        // Settings buttons may not receive taps, so handle them here
        static OpenEditorNode* pressed = nullptr;
        if (set && !FXPopup::s_open && !UpdatePopup::s_shown) {
            for (auto it = set->begin(); it != set->end(); ++it) {
                auto touch = static_cast<CCTouch*>(*it);
                auto pos = touch->getLocation();
                for (auto node : OpenEditorNode::s_nodes) {
                    if (type == CCTOUCHBEGAN && node->hits(pos)) {
                        pressed = node;
                        node->button()->selected();
                    } else if (node == pressed && (type == CCTOUCHENDED || type == CCTOUCHCANCELLED)) {
                        pressed = nullptr;
                        node->button()->unselected();
                        if (type == CCTOUCHENDED && node->hits(pos) &&
                            ccpDistance(touch->getStartLocation(), pos) < 10.f) {
                            node->activate();
                        }
                    }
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
