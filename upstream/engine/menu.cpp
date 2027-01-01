#include "menu.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace obf {

namespace {

std::string low(std::string s) {
    for (char& c : s) c = c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

enum Cls : uint8_t {
    Ref, Unknown,
    // nodes
    NameNode, PathNode, TransformNode, PictureNode, TextNode, EffectNode, SplitNode, CullNode, CullEvent, CullVarEvent, CullVar, ActionNode, Timeout,
    VarTimeout, VarTimeout2, TranslateNode, DisableNode, ClipNode, LocaleNode, BfTransform, BfTransformSize, ButtonNode, NavButton, SliderNode,
    FixedSlider, EditNode, EditInt, AddSub, AddSubNext, VarPicture, FillNode, BinkNode, CreditsNode, ListNode, CrosshairNode,
    // actions
    SetVar, Toggle, CallFn, ActionList, SetPath, RemoveEvent, SplitAction, SetString, Function,
    // data
    Number, Text, WText, LocaleText, Index, DataList, PtrX, PtrY, Add, Sub, Mul, Div, Equal, NotEqual, Less, LessEqual, And, Or, Not, Colour, ListData,
    // effects, events, styles
    ColorFx, VarColorFx, AlphaFx, TurnFx, TypeEv, ButtonEv, AnyKey, StyleLeft, StyleCenter, StyleRight, StyleBlock,
};

// Fields in file order: O object, * objects to the end, f float, i int, b byte, s short string, S long string, W wide string.
struct Layout {
    const char* name;
    Cls cls;
    const char* fields;
};
const Layout kLayouts[] = {
    {"NameNode", NameNode, "O"},
    {"PathNode", PathNode, "O"},
    {"TransformNode", TransformNode, "OffffO"},
    {"PictureNode", PictureNode, "Os"},
    {"TextNode", TextNode, "OOO"},
    {"BfTextNode", TextNode, "OOOO"},
    {"EffectNode", EffectNode, "OO"},
    {"SplitNode", SplitNode, "OO"},
    {"CullNode", CullNode, "OOff"},
    {"CullEventActionNode", CullEvent, "OOO"},
    {"CullVariableAndEventActionNode", CullVarEvent, "OOOO"},
    {"CullVariableActionNode", CullVar, "OOO"},
    {"ActionNode", ActionNode, "OO"},
    {"TimeoutActionNode", Timeout, "OOf"},
    {"BfVariableTimeoutActionNode", VarTimeout, "OOO"},
    {"BfVariableTimeoutActionNode2", VarTimeout2, "OOOO"},
    {"TranslateNode", TranslateNode, "OOO"},
    {"DisableNode", DisableNode, "OO"},
    {"ClipNode", ClipNode, "O"},
    {"BfLocaleNode", LocaleNode, "OO"},
    {"BfTransformNode", BfTransform, "OOOffO"},
    {"BfTransformNodeSize", BfTransformSize, "OffOOO"},
    {"BfButtonNode", ButtonNode, "OssOff"},
    {"BfNavigationButtonNode", NavButton, "OsssObiOOOff"},
    {"BfSliderNode", SliderNode, "OOOfff"},
    {"BfFixedSliderNode", FixedSlider, "OOOffff"},
    {"BfEditNode", EditNode, "OsOiOOb"},
    {"BfEditNodeInt", EditInt, "OsOOiiOOb"},
    {"BfAddSubEffectNode", AddSub, "OOOOOOOOO"},
    {"BfAddSubNextEffectNode", AddSubNext, "OOOOOOOOOO"},
    {"VariablePictureNode", VarPicture, "OOOO"},
    {"BfVariablePictureNode", VarPicture, "OOO"},
    {"BfVariablePictureFillNode", FillNode, "OssOOibb"},
    {"BfBinkNode", BinkNode, "OOOfO"},
    {"BfCreditsNode", CreditsNode, "OOfffO"},
    {"BfNewListBoxNode", ListNode, "OOsOOsssfbbfffffffffffffbf"},
    {"BfCrosshairNode", CrosshairNode, "OOOOOOO"},
    {"SetVariableAction", SetVar, "OO"},
    {"ToggleVariableAction", Toggle, "O"},
    {"CallFunctionAction", CallFn, "O"},
    {"ActionListAction", ActionList, "*"},
    {"SetPathAction", SetPath, "OOffffb"},
    {"RemoveEventAction", RemoveEvent, ""},
    {"SplitAction", SplitAction, "OO"},
    {"SetStringAction", SetString, "OO"},
    {"Function", Function, ""},
    {"IntData", Number, "i"},
    {"FloatData", Number, "f"},
    {"BoolData", Number, "b"},
    {"FloatRefData", Number, ""},
    {"StringData", Text, "S"},
    {"WstringData", WText, "W"},
    {"BfLocaleStringData", LocaleText, "OOO"},
    // The language's own record: one BoolData, "Locale/Valid". Every page with words has it (174 of the three games'
    // 273 menu files); nothing here asks it, the words come from the language's .lexiconAll file.
    {"BfLocaleData", Unknown, ""},
    {"BfEditData", Text, ""},  // an edit field's words: no fields in the file, filled while the page is up
    {"IndexDataData", Index, "OO"},
    {"DataListData", DataList, "*"},
    {"PointerXData", PtrX, ""},
    {"PointerYData", PtrY, ""},
    {"AddData", Add, "OO"},
    {"SubData", Sub, "OO"},
    {"MulData", Mul, "OO"},
    {"DivData", Div, "OO"},
    {"EqualData", Equal, "OO"},
    {"NotEqualData", NotEqual, "OO"},
    {"LessData", Less, "OO"},
    {"LessEqualData", LessEqual, "OO"},
    {"AndData", And, "OO"},
    {"OrData", Or, "OO"},
    {"NotData", Not, "O"},
    {"BfColorData", Colour, "ffff"},
    {"BfListBoxData", ListData, "OOO"},
    {"ColorEffect", ColorFx, "ffff"},
    {"VariableColorEffect", VarColorFx, "OOOO"},
    {"BfMultiplyColorEffect2", AlphaFx, "O"},
    {"RotateEffect", TurnFx, "OO"},
    {"TypeEvent", TypeEv, "bi"},
    {"ButtonEvent", ButtonEv, "bii"},
    {"ExtendedButtonEvent", ButtonEv, "biii"},
    {"AnyKeyEvent", AnyKey, "bi"},
    {"Style", StyleLeft, "s"},
    {"BfOutlineStyle", StyleLeft, "s"},
    {"BfLeftOutlineStyle", StyleLeft, "s"},
    {"BfStyle2", StyleLeft, "s"},
    {"BfStyle", StyleBlock, "s"},
    {"CenterAlignedStyle", StyleCenter, "s"},
    {"BfCenterStyle", StyleCenter, "s"},
    {"RightAlignedStyle", StyleRight, "s"},
};

bool is_node(Cls c) { return c >= NameNode && c <= CrosshairNode; }

struct In {
    const std::vector<uint8_t>& d;
    size_t p = 0;
    template <class T>
    T get(size_t end) {
        if (p + sizeof(T) > end) throw std::runtime_error("menu: field past its record");
        T v;
        std::memcpy(&v, d.data() + p, sizeof v), p += sizeof v;
        return v;
    }
    std::string chars(size_t n, size_t end) {
        if (n > end || p + n > end) throw std::runtime_error("menu: string past its record");
        p += n;
        return std::string(reinterpret_cast<const char*>(d.data()) + p - n, n);
    }
};

// Event types of the files (TypeEvent and the button events)
enum { kPress = 1, kPointerIn = 9, kPointerOut = 10, kPreShow = 13, kPostShow = 14, kPreHide = 15, kPostHide = 16, kPreWaitShow = 17 };

}  // namespace

float DifFont::width(const std::string& s) const {
    int w = 0, last = 0;
    for (unsigned char c : s) {
        auto g = glyphs.find(c);
        if (g == glyphs.end()) continue;
        w += g->second.before + g->second.width + g->second.after;
        if (auto k = kern.find({last, c}); k != kern.end()) w += k->second;
        last = c;
    }
    return static_cast<float>(w);
}

DifFont dif_parse(const std::string& text) {
    std::istringstream in(text);
    DifFont f;
    std::string line;
    auto next = [&] {
        if (!std::getline(in, line)) throw std::runtime_error("dif: short header");
        return std::atoi(line.c_str());
    };
    next(), next(), next();  // "header", version, face
    f.tex_w = next(), f.tex_h = next(), f.height = next();
    next(), next();  // "glyphs", count
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        int v[9], n = 0;
        while (n < 9 && ls >> v[n]) ++n;
        if (n == 9) f.glyphs[v[0]] = {v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]};
        else if (n == 3) f.kern[{v[0], v[1]}] = v[2];
    }
    if (f.glyphs.empty() || f.tex_w <= 0 || f.tex_h <= 0) throw std::runtime_error("dif: no glyphs");
    for (int c = 'A'; c <= 'Z'; ++c)
        if (auto g = f.glyphs.find(c); g != f.glyphs.end()) f.ascent = std::max(f.ascent, g->second.top);
    return f;
}

struct Menu::Obj {
    Cls cls = Ref;
    bool whole = false;            // an IntData: kept without a fraction
    bool in = false, on = false;   // the pointer is inside; a clock or a drag is running
    std::string name;
    std::vector<Obj*> k;
    std::vector<float> n;
    std::vector<std::string> s;
    double v = 0;
    std::string t;
    float clock = 0, from = 0;
    unsigned seen = 0;
    // PathNode: the menu shown, the one leaving, the one asked for; seconds in, out, in wait, out wait
    Obj *now = nullptr, *old = nullptr, *next = nullptr;
    std::array<float, 4> times{};
    float age = 0, old_age = 0;
    bool shown = false, settled = false, started = false;
};
struct Menu::Ctx {
    float x = 0, y = 0, w = kW, h = kH;
    std::array<float, 4> rgba{1, 1, 1, 1};
    float turn = 0;  // radians, anticlockwise, each picture about its own centre
};
struct Menu::Event {
    int type = 0, button = 0;
    bool gone = false;
};

void Menu::List::scroll(int by) { top = std::clamp(top + by, 0, std::max(0, static_cast<int>(rows.size()) - std::max(shown, 1))); }

std::string Menu::level_name(const std::string& file) const {
    // Read from the original: the name with spaces, looked up whatever its case (the lexicons write cassino, Wake, ABERDEEN).
    std::string n = file;
    for (char& c : n) c = c == '_' ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (auto& [k, t] : words_) {
        if (k.size() != n.size() || t.empty()) continue;
        size_t i = 0;
        while (i < n.size() && (k[i] == '_' ? ' ' : std::toupper(static_cast<unsigned char>(k[i]))) == n[i]) ++i;
        if (i == n.size()) return t;
    }
    return n;
}

std::string Menu::word(const std::string& key) const {
    const auto w = words_.find(key);
    return w == words_.end() ? key : w->second;
}

Menu::Menu(const Vfs& vfs, const std::map<std::string, std::string>& words, const std::string& root) : vfs_(vfs), words_(words) {
    root_ = file(root);
    if (!root_) throw std::runtime_error("menu: no " + root);
}
Menu::~Menu() = default;

Menu::Obj* Menu::file(const std::string& name) {
    const std::string n = low(name);
    if (auto f = files_.find(n); f != files_.end()) return f->second;
    files_[n] = nullptr;
    if (!vfs_.has("menu/" + n)) {
        missing.push_back("menu/" + n);
        return nullptr;
    }
    const std::vector<uint8_t> d = vfs_.read("menu/" + n);
    In in{d};
    auto shorts = [&](size_t end) {
        const size_t len = in.get<uint8_t>(end);
        return in.chars(len, end);
    };
    if (shorts(d.size()) != "MemeFile 2.0") throw std::runtime_error("menu: " + n + " is not a MemeFile 2.0");
    std::vector<std::string> table = {""};
    for (std::string s; !(s = shorts(d.size())).empty();) table.push_back(s);
    auto entry = [&](size_t i) { return i < table.size() ? table[i] : std::string(); };

    std::function<void(Obj*, const std::string&, size_t)> body;
    std::function<Obj*(size_t)> object = [&](size_t end) -> Obj* {
        const size_t at = in.p, size = in.get<uint32_t>(end);
        const std::string id = entry(in.get<uint16_t>(end)), cls = entry(in.get<uint16_t>(end));
        if (size < 8 || at + size > end) throw std::runtime_error("menu: bad record in " + n);
        Obj* o = nullptr;
        if (!id.empty() || !cls.empty()) {
            auto it = id.empty() ? named_.end() : named_.find(id);
            if (it != named_.end()) o = it->second;
            else {
                o = &objs_.emplace_back(), o->name = id;
                if (!id.empty()) named_[id] = o;
            }
            if (o->cls == Ref && !cls.empty()) body(o, cls, at + size);  // a shared object: its first copy counts
        }
        in.p = at + size;
        return o;
    };
    body = [&](Obj* o, const std::string& cls, size_t end) {
        const std::string c = cls.rfind("dice::meme::", 0) == 0 ? cls.substr(12) : cls;
        o->cls = Unknown;
        for (const Layout& l : kLayouts) {
            if (c != l.name) continue;
            o->cls = l.cls, o->whole = c == "IntData";
            for (const char* f = l.fields; *f; ++f) switch (*f) {
                case 'O': o->k.push_back(object(end)); break;
                case '*':
                    while (in.p + 8 <= end) o->k.push_back(object(end));
                    break;
                case 'f': o->n.push_back(in.get<float>(end)); break;
                case 'i': o->n.push_back(static_cast<float>(in.get<int32_t>(end))); break;
                case 'b': o->n.push_back(in.get<uint8_t>(end)); break;
                case 's': o->s.push_back(shorts(end)); break;
                case 'S': {
                    const size_t len = in.get<uint32_t>(end);
                    o->t = in.chars(len, end);
                    break;
                }
                case 'W':
                    for (uint32_t len = in.get<uint32_t>(end); len; --len) {
                        const uint16_t w = in.get<uint16_t>(end);
                        o->t += w < 256 ? static_cast<char>(w) : '?';
                    }
                    break;
            }
            if (o->cls == Number && !o->n.empty()) o->v = static_cast<double>(o->n[0]);
            if (o->cls == PathNode) paths_.push_back(o);
            return;
        }
        // Not drawn yet; what follows a node still is.
        if (c.size() > 4 && c.find("Node") != std::string::npos && in.p + 8 <= end) o->k.push_back(object(end));
        if (std::find(missing.begin(), missing.end(), "class " + c) == missing.end()) missing.push_back("class " + c);
    };
    Obj* root = &objs_.emplace_back();
    files_[n] = root;
    const std::string cls = entry(in.get<uint16_t>(d.size()));
    body(root, cls, d.size());
    return root;
}

Menu::Obj* Menu::resolve(Obj* o) { return !o || o->cls != Ref ? o : file(o->name); }

Menu::Obj* Menu::path_of(Obj* layer) {
    Obj* o = resolve(layer);
    while (o && o->cls == NameNode) o = resolve(o->k[0]);
    return o && o->cls == PathNode ? o : nullptr;
}

double Menu::num(const Obj* o) const {
    if (!o) return 0;
    auto a = [&] { return num(o->k[0]); };
    auto b = [&] { return num(o->k[1]); };
    auto same = [&] {
        auto words = [](const Obj* x) { return x && (x->cls == Text || x->cls == WText || x->cls == LocaleText); };
        return words(o->k[0]) && words(o->k[1]) ? str(o->k[0]) == str(o->k[1]) : std::fabs(a() - b()) < 1e-6;
    };
    switch (o->cls) {
        case Number: return o->v;
        case Text:
        case WText: return std::atof(o->t.c_str());
        case PtrX: return static_cast<double>(px_);
        case PtrY: return static_cast<double>(py_);
        case Add: return a() + b();
        case Sub: return a() - b();
        case Mul: return a() * b();
        case Div: {
            const double d = b();
            return d != 0 ? a() / d : 0;
        }
        case Equal: return same();
        case NotEqual: return !same();
        case Less: return a() < b();
        case LessEqual: return a() <= b();
        case And: return truth(o->k[0]) && truth(o->k[1]);
        case Or: return truth(o->k[0]) || truth(o->k[1]);
        case Not: return !truth(o->k[0]);
        case Index: {
            const Obj* l = o->k[0];
            const double i = b();
            return l && i >= 0 && i < static_cast<double>(l->k.size()) ? num(l->k[static_cast<size_t>(i)]) : 0;
        }
        default: return 0;
    }
}

std::string Menu::str(const Obj* o) const {
    if (!o) return "";
    switch (o->cls) {
        case Text:
        case WText: return o->t;
        case LocaleText: {
            const std::string key = str(o->k[2]);
            auto w = words_.find(key);
            return w != words_.end() ? w->second : key;
        }
        case Index: {
            const Obj* l = o->k[0];
            const double i = num(o->k[1]);
            return l && i >= 0 && i < static_cast<double>(l->k.size()) ? str(l->k[static_cast<size_t>(i)]) : "";
        }
        case Ref:
        case Unknown: return "";
        default: {
            char b[32];
            const double v = num(o);
            std::snprintf(b, sizeof b, v == std::floor(v) ? "%.0f" : "%.2f", v);
            return b;
        }
    }
}

double Menu::number(const std::string& name) const {
    auto i = named_.find(name);
    return i == named_.end() ? 0 : num(i->second);
}
std::string Menu::text(const std::string& name) const {
    auto i = named_.find(name);
    return i == named_.end() ? "" : str(i->second);
}
Menu::Obj* Menu::value(const std::string& name) {  // a menu read later finds the game's value here
    Obj*& o = named_[name];
    if (!o) o = &objs_.emplace_back(), o->name = name;
    return o;
}
void Menu::set(const std::string& name, double v) {
    Obj* o = value(name);
    if (o->cls == Ref) o->cls = Number;
    o->v = o->whole ? std::trunc(v) : v;
    if (o->cls != Number) o->t = std::to_string(static_cast<int>(v));
}
void Menu::set(const std::string& name, const std::string& v) {
    Obj* o = value(name);
    if (o->cls == Ref) o->cls = Text;
    o->t = v;
}
bool Menu::open(const std::string& name) { return file(name) != nullptr; }
void Menu::set_item(const std::string& list, int i, const std::string& v) {
    auto l = named_.find(list);
    if (l == named_.end() || i < 0 || i >= static_cast<int>(l->second->k.size())) return;
    if (Obj* o = l->second->k[static_cast<size_t>(i)]) o->cls = o->cls == Ref ? Text : o->cls, o->t = v;
}

void Menu::hop(int dx, int dy) {  // to the nearest place in that direction, sideways distance counting more
    float best = 1e9f, bx = px_, by = py_;
    for (const auto& s : spots_) {
        const float x = s[0] + s[2] / 2, y = s[1] + s[3] / 2, along = (x - px_) * static_cast<float>(dx) + (y - py_) * static_cast<float>(dy);
        const float gap = dx ? std::max(0.0f, std::fabs(y - py_) - s[3] / 2) : std::max(0.0f, std::fabs(x - px_) - s[2] / 2);
        if (along < 6 || s[2] > 500) continue;
        if (const float d = along + gap * 3; d < best) best = d, bx = x, by = y;
    }
    px_ = bx, py_ = by;
}

void Menu::assign(Obj* to, const Obj* from) {
    if (!to || !from) return;
    if (to->cls == Text || to->cls == WText) to->t = str(from);
    else to->v = to->whole ? std::trunc(num(from)) : num(from);
}

void Menu::act(Obj* o, Event* e) {
    if (!o) return;
    switch (o->cls) {
        case ActionList:
        case SplitAction:
            for (Obj* a : o->k) act(a, e);
            break;
        case SetVar:
        case SetString: assign(o->k[0], o->k[1]); break;
        case Toggle:
            if (o->k[0]) o->k[0]->v = !truth(o->k[0]);
            break;
        case CallFn:
            if (o->k[0] && call) call(o->k[0]->name);
            break;
        case RemoveEvent:
            if (e) e->gone = true;
            break;
        case SetPath:
            if (Obj* p = path_of(o->k[0])) p->next = o->k[1], std::copy_n(o->n.begin(), 4, p->times.begin());
            break;
        default: break;
    }
}

Menu::Ctx Menu::inner(const Obj* o, const Ctx& c) const {
    auto f = [&](size_t i) { return static_cast<float>(num(o->k[i])); };
    Ctx r = c;
    if (o->cls == TransformNode) r.x += o->n[0], r.y += o->n[1], r.w = o->n[2], r.h = o->n[3];
    else if (o->cls == BfTransform) r.x += f(1), r.y += f(2), r.w = o->n[0], r.h = o->n[1];
    else if (o->cls == BfTransformSize) r.x += o->n[0], r.y += o->n[1], r.w = f(1), r.h = f(2);
    else if (o->cls == TranslateNode) r.x += f(1), r.y += f(2);
    return r;
}

bool Menu::matches(const Obj* ev, const Event& e, const Ctx& c) const {
    if (!ev || ev->n.size() < 2 || static_cast<int>(ev->n[1]) != e.type) return false;
    const bool pointer = e.type == kPress && e.button == Select;
    switch (ev->cls) {
        case TypeEv: return e.type != kPress || (pointer && over(c.x, c.y, c.w, c.h));
        case ButtonEv: return static_cast<int>(ev->n[2]) == e.button && (!pointer || over(c.x, c.y, c.w, c.h));
        case AnyKey: return true;
        default: return false;
    }
}

void Menu::press(int button) {
    Event e{kPress, button, false};
    send(root_, Ctx{}, e);
}

void Menu::show(Obj* o, int type) {
    Event e{type, 0, false};
    send(o, Ctx{}, e);
}

void Menu::send(Obj* o, const Ctx& c, Event& e) {
    o = resolve(o);
    if (!o || e.gone) return;
    auto kid = [&](size_t i, const Ctx& x) {
        if (i < o->k.size()) send(o->k[i], x, e);
    };
    const bool click = e.type == kPress && e.button == Select;
    switch (o->cls) {
        case PathNode:
            if (o->now && o->shown) send(o->now, c, e);  // a menu on its way out no longer listens
            return;
        case CullNode:
            if (truth(o->k[1])) kid(0, c);
            return;
        case DisableNode:  // its part answers while its condition holds (the game's own use: Campaign's difficulty only
                           // for a new campaign, NewCampaignFlag; Music on/off not while InhibitMenuBehavior is 3 or 4)
            if (truth(o->k[1])) kid(0, c);
            return;
        case TransformNode: kid(0, c), kid(1, inner(o, c)); return;
        case BfTransform:
        case BfTransformSize: kid(0, c), kid(3, inner(o, c)); return;
        case TranslateNode: kid(0, inner(o, c)); return;
        case SplitNode: kid(0, c), kid(1, c); return;
        case CullEvent:
            kid(0, c);
            if (!e.gone && matches(o->k[2], e, c)) act(o->k[1], &e);
            return;
        case CullVarEvent:
            kid(0, c);
            if (!e.gone && matches(o->k[3], e, c) && truth(o->k[2])) act(o->k[1], &e);
            return;
        case ButtonNode:
            kid(0, c);
            if (!e.gone && click && over(c.x, c.y, o->n[0], o->n[1])) act(o->k[1], &e);
            return;
        case NavButton:
            kid(0, c);
            if (!e.gone && click && over(c.x, c.y, o->n[2], o->n[3])) {
                if (o->k[3] && o->n[1] != 0) o->k[3]->v = static_cast<double>(o->n[1]);
                act(o->k[1], &e);
            }
            return;
        case ListNode: {
            kid(0, c);
            if (e.gone || !click || !o->k[1] || o->n[0] <= 0 || !over(c.x, c.y, c.w, c.h)) return;
            List& l = lists_[o->k[1]->name];
            const int row = static_cast<int>((py_ - c.y) / o->n[0]) - 1;  // the first row's height stays free
            if (row >= 0 && row < l.shown && l.top + row < static_cast<int>(l.rows.size())) l.selected = l.top + row, act(o->k[3], &e);
            return;
        }
        default:
            if (is_node(o->cls)) kid(0, c);
    }
}

void Menu::run(Obj* o, const Ctx& c, float dt) {
    o = resolve(o);
    if (!o) return;
    auto kid = [&](size_t i, const Ctx& x) {
        if (i < o->k.size()) run(o->k[i], x, dt);
    };
    const bool back = o->seen + 1 != turn_;  // not on screen in the last turn
    o->seen = turn_;
    auto pointer = [&](const Obj* ev, const Obj* when) {
        const bool inside = over(c.x, c.y, c.w, c.h), was = o->in && !back;
        o->in = inside;
        if (inside != was && matches(ev, Event{inside ? kPointerIn : kPointerOut, 0, false}, c) && (!when || truth(when))) act(o->k[1], nullptr);
    };
    switch (o->cls) {
        case PathNode:
            if (o->old) run(o->old, c, dt);
            if (o->now && o->shown) run(o->now, c, dt);
            return;
        case CullNode:
            if (truth(o->k[1])) kid(0, c);
            return;
        case TransformNode: kid(0, c), kid(1, inner(o, c)); return;
        case BfTransform:
        case BfTransformSize: kid(0, c), kid(3, inner(o, c)); return;
        case TranslateNode: kid(0, inner(o, c)); return;
        case SplitNode: kid(0, c), kid(1, c); return;
        case CullEvent: kid(0, c), pointer(o->k[2], nullptr); return;
        case CullVarEvent: kid(0, c), pointer(o->k[3], o->k[2]); return;
        case CullVar:
            kid(0, c);
            if (truth(o->k[2])) act(o->k[1], nullptr);
            return;
        case ActionNode: kid(0, c), act(o->k[1], nullptr); return;
        case Timeout:
        case VarTimeout:
            kid(0, c);
            if (back) o->clock = 0, o->on = false;
            o->clock += dt;
            if (!o->on && o->clock >= (o->cls == Timeout ? o->n[0] : static_cast<float>(num(o->k[2])))) o->on = true, act(o->k[1], nullptr);
            return;
        case VarTimeout2: {
            kid(0, c);
            Obj* t = o->k[2];
            if (!t) return;
            const double limit = num(o->k[3]), was = t->v;
            t->v = was + static_cast<double>(dt);
            if (was < limit && t->v >= limit) act(o->k[1], nullptr);
            return;
        }
        case AddSub:
        case AddSubNext: {  // value, end, start time, start part, end time, delay, up, (next action,) go
            kid(0, c);
            Obj *value = o->k[1], *go = o->k.back();
            if (!value || !go) return;
            if (!truth(go)) {
                o->on = false;
                return;
            }
            if (!o->on) o->on = true, o->clock = 0, o->from = static_cast<float>(value->v);
            o->clock += dt;
            // The start part of the way at the start time, all of it at the end time (our reading of the fields' names).
            auto f = [&](size_t i) { return static_cast<float>(num(o->k[i])); };
            const float t = o->clock - f(6), t0 = f(3), p0 = f(4), t1 = f(5);
            const float part = t >= t1 ? 1 : t <= 0 ? 0 : t < t0 ? p0 * t / t0 : p0 + (1 - p0) * (t - t0) / (t1 - t0);
            const double v = static_cast<double>(o->from) + (num(o->k[2]) - static_cast<double>(o->from)) * static_cast<double>(part);
            value->v = value->whole ? std::trunc(v) : v;
            if (part >= 1) {
                o->on = false, go->v = 0;
                if (o->cls == AddSubNext) act(o->k[8], nullptr);
            }
            return;
        }
        case NavButton: {
            kid(0, c);
            const bool inside = over(c.x, c.y, o->n[2], o->n[3]), was = o->in && !back;
            o->in = inside;
            if (inside && !was && o->k[4]) o->k[4]->v = 1;
            if (Obj* d = o->k[2]) {
                const double index = static_cast<double>(o->n[1]);
                if (inside && !was) d->v = index;
                else if (!inside && was && d->v == index) d->v = 0;
            }
            return;
        }
        case ButtonNode: kid(0, c), o->in = over(c.x, c.y, o->n[0], o->n[1]); return;
        case SliderNode:
        case FixedSlider: {
            kid(0, c);
            if (!held_) o->on = false;
            else if (over(c.x - 6, c.y - 6, c.w + 12, c.h + 12)) o->on = true;
            if (!o->on || !o->k[2]) return;
            float v = o->n[0] + (o->n[1] - o->n[0]) * std::clamp((px_ - c.x) / std::max(c.w, 1.0f), 0.0f, 1.0f);
            if (o->cls == FixedSlider && o->n[3] > 0) v = o->n[0] + std::round((v - o->n[0]) / o->n[3]) * o->n[3];
            o->k[2]->v = static_cast<double>(o->k[2]->whole ? std::round(v) : v);
            return;
        }
        case CreditsNode:  // value, end, start again at, seconds for the whole way, go
            kid(0, c);
            if (!o->k[1] || !truth(o->k[2])) return;
            o->k[1]->v += static_cast<double>(dt * (o->n[0] - o->n[1]) / std::max(o->n[2], 1.0f));
            if (o->k[1]->v < static_cast<double>(o->n[0])) o->k[1]->v = static_cast<double>(o->n[1]);
            return;
        default:
            if (is_node(o->cls)) kid(0, c);
    }
}

void Menu::tick(float dt) {
    ++turn_;
    for (size_t i = 0; i < paths_.size(); ++i) {  // grows when a menu is read for the first time
        Obj* p = paths_[i];
        if (!p->started) p->started = true, p->next = p->k[0];
        if (p->next) {
            Obj* to = resolve(p->next);
            p->next = nullptr;
            if (to && to != p->now) {
                if (p->old) show(p->old, kPostHide);
                p->old = p->shown ? p->now : nullptr, p->old_age = 0;
                if (p->old) show(p->old, kPreHide);
                p->now = to, p->shown = p->settled = false, p->age = 0;
                show(to, kPreWaitShow);
            }
        }
        if (p->old && (p->old_age += dt) >= p->times[1] + p->times[3]) {
            Obj* o = p->old;
            p->old = nullptr;
            show(o, kPostHide);
        }
        if (p->now) {
            p->age += dt;
            if (!p->shown && p->age >= p->times[2]) p->shown = true, show(p->now, kPreShow);
            if (p->shown && !p->settled && p->age >= p->times[2] + p->times[0]) p->settled = true, show(p->now, kPostShow);
        }
    }
    run(root_, Ctx{}, dt);
}

const std::string& Menu::picture(const std::string& p) {
    auto [it, fresh] = pictures_.try_emplace(p);
    if (!fresh) return it->second;
    std::string s = low(p);
    if (s.size() > 4 && s[s.size() - 4] == '.') s.resize(s.size() - 4);
    std::vector<std::string> tries = {"menu/texture/" + s, s, "texture/" + s};
    if (s.rfind("../", 0) == 0) tries = {s.substr(3), "menu/" + s.substr(3)};
    for (const std::string& t : tries)
        if (vfs_.has(t + ".dds") || vfs_.has(t + ".tga")) return it->second = t;
    missing.push_back(p);
    return it->second;
}

const DifFont& Menu::font(const std::string& name) {
    auto [it, fresh] = fonts_.try_emplace(low(name));
    if (!fresh) return it->second;
    std::string s = it->first;
    if (s.size() > 4) s.resize(s.size() - 4);
    s = "font/" + s;
    if (!vfs_.has(s + ".dif") || !vfs_.has(s + ".tga")) {
        missing.push_back(s);
        return it->second;
    }
    const std::vector<uint8_t> d = vfs_.read(s + ".dif"), t = vfs_.read(s + ".tga");
    it->second = dif_parse(std::string(d.begin(), d.end()));
    it->second.texture = s;
    if (t.size() > 18) it->second.tex_w = t[12] | t[13] << 8, it->second.tex_h = t[14] | t[15] << 8;  // cut to its rows in use
    return it->second;
}

void Menu::write(const DifFont& f, const std::string& s, float x, float y, const float rgba[4], std::vector<HudQuad>& out) {
    int last = 0;
    const float W = static_cast<float>(f.tex_w), H = static_cast<float>(f.tex_h);
    for (unsigned char c : s) {
        auto it = f.glyphs.find(c);
        if (it == f.glyphs.end()) continue;
        const DifFont::Glyph& g = it->second;
        if (auto k = f.kern.find({last, c}); k != f.kern.end()) x += static_cast<float>(k->second);
        last = c;
        x += static_cast<float>(g.before);
        if (c != ' ') {
            HudQuad q{};
            q.x = x, q.y = y + static_cast<float>(f.height - g.top), q.w = static_cast<float>(g.u1 - g.u0), q.h = static_cast<float>(g.v1 - g.v0);
            q.u0 = static_cast<float>(g.u0) / W, q.v0 = static_cast<float>(g.v0) / H, q.u1 = static_cast<float>(g.u1) / W, q.v1 = static_cast<float>(g.v1) / H;
            std::copy_n(rgba, 4, q.rgba), q.tex = f.texture, q.mask = true;
            out.push_back(std::move(q));
        }
        x += static_cast<float>(g.width + g.after);
    }
}

void Menu::draw(std::vector<HudQuad>& out) {
    spots_.clear(), controls_.clear(), said_.clear();
    paint(root_, Ctx{}, out);
}

void Menu::paint(Obj* o, const Ctx& c, std::vector<HudQuad>& out) {
    o = resolve(o);
    if (!o) return;
    const std::vector<float>& n = o->n;
    auto kid = [&](size_t i, const Ctx& x) {
        if (i < o->k.size()) paint(o->k[i], x, out);
    };
    auto f = [&](size_t i) { return static_cast<float>(num(o->k[i])); };
    auto quad = [&](float x, float y, float w, float h, const std::string& tex, const float* tint) {
        if (c.rgba[3] <= 0.002f) return;
        HudQuad q{};
        q.x = x, q.y = y, q.w = w, q.h = h, q.u0 = tex.empty() ? -1.0f : 0.0f, q.u1 = q.v1 = 1, q.tex = tex, q.angle = -c.turn;
        for (size_t i = 0; i < 4; ++i) q.rgba[i] = c.rgba[i] * (tint ? tint[i] : 1);
        out.push_back(std::move(q));
    };
    auto pic = [&](const std::string& p) {  // no name: a plain rectangle in the colour in force
        const std::string& t = p.empty() ? p : picture(p);
        if (p.empty() || !t.empty()) quad(c.x, c.y, c.w, c.h, t, nullptr);
    };
    auto spot = [&](float x, float y, float w, float h, Control::Kind kind = Control::Click, float value = 0, bool lit = false) {
        if (c.rgba[3] <= 0.3f) return;
        spots_.push_back({x, y, w, h});
        Control k;
        k.kind = kind, k.x = x, k.y = y, k.w = w, k.h = h, k.value = value, k.lit = lit;
        controls_.push_back(std::move(k));
    };
    auto clicks = [](const Obj* ev) { return ev && ev->n.size() > 1 && ev->n[1] == kPress && (ev->cls == TypeEv || (ev->cls == ButtonEv && ev->n[2] == Select)); };
    switch (o->cls) {
        case PathNode: {
            auto fade = [&](Obj* t, float part) {
                Ctx e = c;
                e.rgba[3] *= std::clamp(part, 0.0f, 1.0f);
                paint(t, e, out);
            };
            if (o->old) fade(o->old, o->times[1] > 0 ? 1 - (o->old_age - o->times[3]) / o->times[1] : 1);
            if (o->now && o->shown) fade(o->now, o->times[0] > 0 ? (o->age - o->times[2]) / o->times[0] : 1);
            return;
        }
        case CullNode:
            if (truth(o->k[1])) kid(0, c);
            return;
        case TransformNode: kid(1, inner(o, c)), kid(0, c); return;
        case BfTransform:
        case BfTransformSize: kid(3, inner(o, c)), kid(0, c); return;
        case TranslateNode: kid(0, inner(o, c)); return;
        case SplitNode: kid(1, c), kid(0, c); return;
        case EffectNode: {
            Ctx e = c;
            if (const Obj* x = o->k[1]) {
                if (x->cls == ColorFx) for (size_t i = 0; i < 4; ++i) e.rgba[i] *= x->n[i];
                if (x->cls == VarColorFx) for (size_t i = 0; i < 4; ++i) e.rgba[i] *= static_cast<float>(num(x->k[i]));
                if (x->cls == TurnFx) e.turn += static_cast<float>(num(x->k[0]));
                if (x->cls == AlphaFx) e.rgba[3] *= static_cast<float>(num(x->k[0]));
            }
            kid(0, e);
            return;
        }
        case PictureNode: pic(o->s[0]), kid(0, c); return;
        case VarPicture:
            if (const std::string p = str(o->k[1]); !p.empty()) pic(p);
            kid(0, c);
            return;
        case FillNode:  // empty picture, full picture, value, most, the length that fills, 1: to the right
            // shortcut: the upright ones (the HUD's own bars) are left out, hud.cpp draws those
            if (n[1] != 0 && n[0] > 0 && c.w > 0) {
                const float part = std::clamp(f(1) / std::max(f(2), 1e-6f), 0.0f, 1.0f) * n[0] / c.w;
                pic(o->s[0]);
                const std::string& full = picture(o->s[1]);
                if (!full.empty() && part > 0 && c.rgba[3] > 0.002f) quad(c.x, c.y, c.w * part, c.h, full, nullptr), out.back().u1 = part;
            }
            kid(0, c);
            return;
        case BinkNode:  // shortcut: the still picture named for it, not the film
            if (const std::string p = str(o->k[2]); !p.empty() && truth(o->k[3])) pic(p);
            kid(0, c);
            return;
        case CullEvent:
        case CullVarEvent:
            if (clicks(o->k.back())) spot(c.x, c.y, c.w, c.h);
            kid(0, c);
            return;
        case ButtonNode: pic(o->s[o->in && !o->s[1].empty() ? 1 : 0]), spot(c.x, c.y, n[0], n[1]), kid(0, c); return;
        case NavButton: {
            const double index = static_cast<double>(n[1]);
            const bool clicked = o->k[3] && index != 0 && o->k[3]->v == index, hot = o->k[2] && index != 0 ? o->k[2]->v == index : o->in;
            if (n[0] == 0) pic(o->s[clicked ? 2 : 0]);  // the button itself; one marked "mouse over" only lights up
            else if (hot && !clicked) pic(o->s[1]);
            spot(c.x, c.y, n[2], n[3], Control::Click, 0, clicked), kid(0, c);
            return;
        }
        case SliderNode:
        case FixedSlider: {
            Ctx s = c;
            const float part = std::clamp((f(2) - n[0]) / std::max(n[1] - n[0], 1e-6f), 0.0f, 1.0f);
            s.x += part * (c.w - 7);
            kid(1, s), spot(c.x, c.y, c.w, c.h, Control::Slider, part);
            if (c.rgba[3] > 0.3f) controls_.back().lo = n[0], controls_.back().hi = n[1], controls_.back().notch = o->cls == FixedSlider ? n[3] : 0;
            kid(0, c);
            return;
        }
        case TextNode: {
            const Obj* st = o->k[2];
            if (st && !st->s.empty()) {
                const DifFont& font_ = font(st->s[0]);
                const std::string s = str(o->k[1]) + "\n";
                std::string line;
                float y = c.y;
                auto put = [&](const std::string& l) {
                    const float w = font_.width(l);
                    if (c.rgba[3] > 0.05f && !l.empty()) said_.push_back({l, st->cls == StyleCenter ? std::floor(c.x + (c.w - w) / 2) : st->cls == StyleRight ? c.x + c.w - w : c.x, y, w, c.rgba[3]});
                    write(font_, l, st->cls == StyleCenter ? std::floor(c.x + (c.w - w) / 2) : st->cls == StyleRight ? c.x + c.w - w : c.x, y, c.rgba.data(), out);
                    y += static_cast<float>(font_.height + 2);
                };
                for (char ch : s) {  // blocks also break at their width
                    if (ch == '\n') put(line), line.clear();
                    else if (ch != '\r') line += ch;
                    if (st->cls == StyleBlock && c.w > 60 && font_.width(line) > c.w)
                        if (const size_t b = line.rfind(' '); b != std::string::npos && b > 0) put(line.substr(0, b)), line.erase(0, b + 1);
                }
            }
            kid(0, c);
            return;
        }
        case EditNode:
        case EditInt: {
            const std::string s = str(o->k[1]);
            if (c.rgba[3] > 0.05f && !s.empty()) said_.push_back({s, c.x, c.y, font(o->s[0]).width(s), c.rgba[3]});
            write(font(o->s[0]), s, c.x, c.y, c.rgba.data(), out), kid(0, c);
            return;
        }
        case ListNode: {
            if (!o->k[1]) return kid(0, c);
            // numbers: row height, can be chosen, border, ground (3), bar width (7), frame (8), chosen row (12), hint, bar offset (17)
            List& l = lists_[o->k[1]->name];
            const DifFont& font_ = font(o->s[0]);
            const float row = std::max(n[0], 6.0f), count = static_cast<float>(l.rows.size());
            const float wide = c.w - n[7] - 3 * n[17];  // shortcut: read off the pages' own frames, not from the original's code
            l.shown = std::max(1, static_cast<int>((c.h - 2 * row) / row)), l.scroll(0);
            for (int i = 0; i < l.shown && l.top + i < static_cast<int>(l.rows.size()); ++i) {
                const float y = c.y + static_cast<float>(i + 1) * row + l.dy;
                if (n[1] != 0 && l.top + i == l.selected) quad(c.x, y, wide, row, "", &n[12]);
                std::string rest = l.rows[static_cast<size_t>(l.top + i)];
                std::array<float, 4> ink{c.rgba[0], c.rgba[1], c.rgba[2], c.rgba[3]};
                if (const size_t at = static_cast<size_t>(l.top + i); at < l.tints.size())
                    for (size_t k = 0; k < 3; ++k) ink[k] *= l.tints[at][k];
                for (size_t k = 0;; ++k) {
                    const size_t tab = rest.find('\t');
                    const float at = k && k <= l.stops.size() ? l.stops[k - 1] : 3.0f + l.dx;
                    const std::string piece = rest.substr(0, tab);
                    const float wy = std::floor(y + (row + static_cast<float>(font_.ascent)) / 2) - static_cast<float>(font_.height);
                    if (c.rgba[3] > 0.05f && !piece.empty()) said_.push_back({piece, c.x + at, wy, font_.width(piece), c.rgba[3]});
                    write(font_, piece, c.x + at, wy, ink.data(), out);
                    if (tab == std::string::npos) break;
                    rest.erase(0, tab + 1);
                }
                if (n[1] != 0) {
                    spot(c.x, y, wide, row, Control::Row, 0, l.top + i == l.selected);
                    if (c.rgba[3] > 0.3f) controls_.back().list = o->k[1]->name, controls_.back().row = l.top + i;
                }
            }
            if (static_cast<int>(l.rows.size()) > l.shown && n[7] > 0) {
                const float shown = static_cast<float>(l.shown), top = c.y + row + 10, all = c.h - row - 30, h = std::max(8.0f, all * shown / count);
                const float tint[4] = {n[8], n[9], n[10], 1};
                quad(c.x + c.w - n[7] - n[17], top + (all - h) * static_cast<float>(l.top) / (count - shown), n[7], h, "", tint);
            }
            kid(0, c);
            return;
        }
        case CrosshairNode: {  // radius, length, thickness, spread, colour
            const float r = f(1) + f(4), len = f(2), th = std::max(1.0f, f(3)), x = c.x, y = c.y;
            const float* tint = o->k[5] && o->k[5]->n.size() == 4 ? o->k[5]->n.data() : nullptr;
            quad(x - r - len, y - th / 2, len, th, "", tint), quad(x + r, y - th / 2, len, th, "", tint);
            quad(x - th / 2, y - r - len, th, len, "", tint), quad(x - th / 2, y + r, th, len, "", tint);
            kid(0, c);
            return;
        }
        case CreditsNode: {
            Ctx s = c;
            s.y += f(1);
            kid(0, s);
            return;
        }
        default:
            if (is_node(o->cls) || o->cls == Unknown) kid(0, c);
    }
}

}  // namespace obf
