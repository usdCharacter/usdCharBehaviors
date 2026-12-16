#include "translators/core/portable.h"

#include "brainOps/ops.h"
#include "translators/core/conventions.h"
#include "translators/core/rigLimit.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <map>
#include <set>

namespace brainXlate {

// --- small helpers -------------------------------------------------------------

const char *
CmpOpSymbol(CmpOp op)
{
    switch (op) {
    case CmpOp::Less: return "<";
    case CmpOp::LessEqual: return "<=";
    case CmpOp::Greater: return ">";
    case CmpOp::GreaterEqual: return ">=";
    case CmpOp::Equal: return "==";
    case CmpOp::NotEqual: return "!=";
    }
    return "?";
}

const char *
ParamFeedName(ParamFeed feed)
{
    switch (feed) {
    case ParamFeed::None: return "none";
    case ParamFeed::Channel: return "channel";
    case ParamFeed::Tap: return "tap";
    case ParamFeed::Sensor: return "sensor";
    case ParamFeed::SlotWrite: return "logic";
    case ParamFeed::Held: return "held";
    case ParamFeed::External: return "external";
    }
    return "unknown";
}

Expr
Expr::Constant(bool value)
{
    Expr e;
    e.kind = value ? Kind::True : Kind::False;
    return e;
}

Expr
Expr::Parameter(uint32_t param)
{
    Expr e;
    e.kind = Kind::Param;
    e.param = param;
    return e;
}

Expr
Expr::Float(float value)
{
    Expr e;
    e.kind = Kind::Number;
    e.number = value;
    return e;
}

Expr
Expr::Unary(Kind kind, Expr a)
{
    Expr e;
    e.kind = kind;
    e.args.push_back(std::move(a));
    return e;
}

Expr
Expr::Binary(Kind kind, Expr a, Expr b)
{
    Expr e;
    e.kind = kind;
    e.args.push_back(std::move(a));
    e.args.push_back(std::move(b));
    return e;
}

Expr
Expr::Compare(CmpOp op, Expr a, Expr b)
{
    Expr e = Binary(Kind::Cmp, std::move(a), std::move(b));
    e.op = op;
    return e;
}

uint64_t
Fnv1a64(const std::string &text)
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const char c : text) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3ull;
    }
    return hash;
}

std::string
Identifier(const std::string &text)
{
    std::string out;
    for (const char c : text) {
        const bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                          (c >= '0' && c <= '9') || c == '_';
        if (keep)
            out += c;
        else if (!out.empty() && out.back() != '_')
            out += '_';
    }
    while (!out.empty() && out.back() == '_')
        out.pop_back();
    if (out.empty())
        return "_";
    if (out[0] >= '0' && out[0] <= '9')
        out = "_" + out;
    return out;
}

std::string
LabelTail(const std::string &label, int parts)
{
    size_t at = label.size();
    for (int i = 0; i < parts; ++i) {
        const size_t slash = label.rfind('/', at == 0 ? 0 : at - 1);
        if (slash == std::string::npos || at == 0) {
            at = 0;
            break;
        }
        at = slash;
        if (i + 1 < parts)
            continue;
        ++at;
    }
    if (at > 0 && at < label.size() && label[at] == '/')
        ++at;
    return label.substr(at);
}

std::string
ElementId(const std::vector<ElementInfo> &infos, uint32_t index,
          const std::string &label)
{
    if (index < infos.size() && !infos[index].id.empty())
        return infos[index].id;
    return "label:" + label;
}

std::string
PrintExpr(const Expr &e, const PortableBrain &brain, const ExprSyntax &s)
{
    using K = Expr::Kind;
    switch (e.kind) {
    case K::True: return s.trueText;
    case K::False: return s.falseText;
    case K::Param:
        return std::string(s.paramPrefix) +
               (e.param < brain.params.size() ? brain.params[e.param].name
                                              : std::string("_"));
    case K::Number: {
        std::string text = FormatFloat(e.number);
        if (text.find_first_of(".eE") == std::string::npos &&
            text.find("nan") == std::string::npos)
            text += ".0";
        return text;
    }
    case K::Not: return "(" + std::string(s.notOp) + PrintExpr(e.args[0], brain, s) + ")";
    case K::And:
        return "(" + PrintExpr(e.args[0], brain, s) + s.andOp +
               PrintExpr(e.args[1], brain, s) + ")";
    case K::Or:
        return "(" + PrintExpr(e.args[0], brain, s) + s.orOp +
               PrintExpr(e.args[1], brain, s) + ")";
    case K::Xor:
        return "(" + PrintExpr(e.args[0], brain, s) + s.xorOp +
               PrintExpr(e.args[1], brain, s) + ")";
    case K::Cmp:
        return "(" + PrintExpr(e.args[0], brain, s) + " " + CmpOpSymbol(e.op) +
               " " + PrintExpr(e.args[1], brain, s) + ")";
    }
    return s.falseText;
}

// --- DNF -------------------------------------------------------------------------

namespace {

CmpOp
Negate(CmpOp op)
{
    switch (op) {
    case CmpOp::Less: return CmpOp::GreaterEqual;
    case CmpOp::LessEqual: return CmpOp::Greater;
    case CmpOp::Greater: return CmpOp::LessEqual;
    case CmpOp::GreaterEqual: return CmpOp::Less;
    case CmpOp::Equal: return CmpOp::NotEqual;
    case CmpOp::NotEqual: return CmpOp::Equal;
    }
    return op;
}

CmpOp
Mirror(CmpOp op)
{
    switch (op) {
    case CmpOp::Less: return CmpOp::Greater;
    case CmpOp::LessEqual: return CmpOp::GreaterEqual;
    case CmpOp::Greater: return CmpOp::Less;
    case CmpOp::GreaterEqual: return CmpOp::LessEqual;
    default: return op;
    }
}

using Dnf = std::vector<std::vector<Literal>>;

bool
Product(const Dnf &a, const Dnf &b, size_t maxTerms, Dnf *out)
{
    if (a.size() * b.size() > maxTerms)
        return false;
    out->clear();
    for (const auto &x : a)
        for (const auto &y : b) {
            std::vector<Literal> term = x;
            term.insert(term.end(), y.begin(), y.end());
            out->push_back(std::move(term));
        }
    return true;
}

bool
Dnfize(const Expr &e, bool negate, size_t maxTerms, Dnf *out)
{
    using K = Expr::Kind;
    out->clear();
    switch (e.kind) {
    case K::True:
    case K::False:
        if ((e.kind == K::True) != negate)
            out->push_back({});
        return true;
    case K::Param: {
        Literal literal;
        literal.kind = Literal::Kind::BoolParam;
        literal.param = e.param;
        literal.value = !negate;
        out->push_back({literal});
        return true;
    }
    case K::Number:
        return false;
    case K::Not:
        return Dnfize(e.args[0], !negate, maxTerms, out);
    case K::Xor: {
        if (negate) {
            // not (a xor b) == (a and b) or (not a and not b)
            Expr both = Expr::Binary(K::And, e.args[0], e.args[1]);
            Expr neither = Expr::Binary(K::And, Expr::Unary(K::Not, e.args[0]),
                                        Expr::Unary(K::Not, e.args[1]));
            return Dnfize(Expr::Binary(K::Or, both, neither), false, maxTerms,
                          out);
        }
        // a xor b == (a and not b) or (not a and b)
        Expr left = Expr::Binary(K::And, e.args[0],
                                 Expr::Unary(K::Not, e.args[1]));
        Expr right = Expr::Binary(K::And, Expr::Unary(K::Not, e.args[0]),
                                  e.args[1]);
        return Dnfize(Expr::Binary(K::Or, left, right), negate, maxTerms, out);
    }
    case K::And:
    case K::Or: {
        Dnf a, b;
        if (!Dnfize(e.args[0], negate, maxTerms, &a) ||
            !Dnfize(e.args[1], negate, maxTerms, &b))
            return false;
        const bool isOr = (e.kind == K::Or) != negate;
        if (isOr) {
            *out = a;
            out->insert(out->end(), b.begin(), b.end());
            return out->size() <= maxTerms;
        }
        return Product(a, b, maxTerms, out);
    }
    case K::Cmp: {
        const Expr &a = e.args[0];
        const Expr &b = e.args[1];
        Literal literal;
        CmpOp op = negate ? Negate(e.op) : e.op;
        if (a.kind == K::Number && b.kind == K::Number) {
            const float x = a.number, y = b.number;
            bool value = false;
            switch (e.op) {
            case CmpOp::Less: value = x < y; break;
            case CmpOp::LessEqual: value = x <= y; break;
            case CmpOp::Greater: value = x > y; break;
            case CmpOp::GreaterEqual: value = x >= y; break;
            case CmpOp::Equal: value = x == y; break;
            case CmpOp::NotEqual: value = x != y; break;
            }
            if (value != negate)
                out->push_back({});
            return true;
        }
        if (a.kind == K::Param && b.kind == K::Number) {
            literal.kind = Literal::Kind::CmpConst;
            literal.param = a.param;
            literal.number = b.number;
        } else if (a.kind == K::Number && b.kind == K::Param) {
            literal.kind = Literal::Kind::CmpConst;
            literal.param = b.param;
            literal.number = a.number;
            op = Mirror(op);
        } else {
            literal.kind = Literal::Kind::CmpParams;
            literal.param = a.param;
            literal.param2 = b.param;
        }
        literal.op = op;
        out->push_back({literal});
        return true;
    }
    }
    return false;
}

} // namespace

bool
ToDnf(const Expr &expr, size_t maxTerms, std::vector<std::vector<Literal>> *out)
{
    return Dnfize(expr, false, maxTerms, out);
}

// --- the analysis ---------------------------------------------------------------

namespace {

using brain::BrainDesc;
using brain::DescRef;
using brain::ValueType;

/// A comparison with the same result as the runtime's for every float the
/// parameter can hold, written with finite constants only: no engine
/// expression or condition format can hold an infinity or a NaN (they
/// printed as `null`). Two constants fold; NaN folds (only != holds); an
/// infinite constant becomes a comparison against +-FLT_MAX.
Expr
ExactCompare(CmpOp op, Expr a, Expr b)
{
    using K = Expr::Kind;
    if (a.kind == K::Number && b.kind == K::Number) {
        const float x = a.number, y = b.number;
        switch (op) {
        case CmpOp::Less: return Expr::Constant(x < y);
        case CmpOp::LessEqual: return Expr::Constant(x <= y);
        case CmpOp::Greater: return Expr::Constant(x > y);
        case CmpOp::GreaterEqual: return Expr::Constant(x >= y);
        case CmpOp::Equal: return Expr::Constant(x == y);
        case CmpOp::NotEqual: return Expr::Constant(x != y);
        }
    }
    if (a.kind == K::Number && b.kind != K::Number) {
        // c op p == p mirror(op) c
        CmpOp mirrored = op;
        switch (op) {
        case CmpOp::Less: mirrored = CmpOp::Greater; break;
        case CmpOp::LessEqual: mirrored = CmpOp::GreaterEqual; break;
        case CmpOp::Greater: mirrored = CmpOp::Less; break;
        case CmpOp::GreaterEqual: mirrored = CmpOp::LessEqual; break;
        default: break;
        }
        if (!std::isfinite(a.number))
            return ExactCompare(mirrored, std::move(b), std::move(a));
        return Expr::Compare(op, std::move(a), std::move(b));
    }
    if (b.kind != K::Number || std::isfinite(b.number))
        return Expr::Compare(op, std::move(a), std::move(b));
    const float c = b.number;
    if (std::isnan(c))
        return Expr::Constant(op == CmpOp::NotEqual);
    const Expr &p = a;
    if (c > 0) {
        const Expr above = Expr::Compare(CmpOp::Greater, p, Expr::Float(FLT_MAX));
        const Expr finiteOrLow = Expr::Compare(CmpOp::LessEqual, p, Expr::Float(FLT_MAX));
        switch (op) {
        case CmpOp::Less: return finiteOrLow;
        case CmpOp::LessEqual: return Expr::Binary(K::Or, finiteOrLow, above);
        case CmpOp::Greater: return Expr::Constant(false);
        case CmpOp::GreaterEqual:
        case CmpOp::Equal: return above;
        case CmpOp::NotEqual: return Expr::Unary(K::Not, above);
        }
    }
    const Expr below = Expr::Compare(CmpOp::Less, p, Expr::Float(-FLT_MAX));
    const Expr finiteOrHigh = Expr::Compare(CmpOp::GreaterEqual, p, Expr::Float(-FLT_MAX));
    switch (op) {
    case CmpOp::Greater: return finiteOrHigh;
    case CmpOp::GreaterEqual: return Expr::Binary(K::Or, finiteOrHigh, below);
    case CmpOp::Less: return Expr::Constant(false);
    case CmpOp::LessEqual:
    case CmpOp::Equal: return below;
    case CmpOp::NotEqual: return Expr::Unary(K::Not, below);
    }
    return Expr::Constant(false);
}

uint32_t
Ticks(double seconds, double tickRate)
{
    const double ticks = std::round(seconds * tickRate);
    return ticks <= 0 ? 0u : uint32_t(std::min(ticks, 4294967295.0));
}

/// Engine names, stable per id: an id the previous export named keeps
/// that name; the rest are made from a preferred text, unique per space.
class Names {
public:
    explicit Names(const TranslateContext &context) : _context(context) {}

    /// Reserves the names the previous export gave to \p ids, so that a
    /// new element cannot take a kept name.
    void Reserve(const std::string &space, const std::string &id)
    {
        if (!_context.hasPrevious)
            return;
        const ManifestEntry *entry = _context.previous.Find(id);
        if (entry && !entry->object.empty() &&
            entry->kind == space)
            _taken[space].insert(entry->object);
    }

    std::string Assign(const std::string &space, const std::string &id,
                       const std::string &preferred)
    {
        if (_context.hasPrevious) {
            const ManifestEntry *entry = _context.previous.Find(id);
            if (entry && entry->kind == space && !entry->object.empty() &&
                !_given[space].count(entry->object)) {
                _given[space].insert(entry->object);
                return entry->object;
            }
        }
        std::string base = Identifier(preferred);
        std::string name = base;
        for (int n = 2; _taken[space].count(name) || _given[space].count(name);
             ++n)
            name = base + "_" + std::to_string(n);
        _given[space].insert(name);
        return name;
    }

private:
    const TranslateContext &_context;
    std::map<std::string, std::set<std::string>> _taken, _given;
};

class Builder {
public:
    Builder(const BrainDesc &desc, const TranslateContext &context,
            const TargetTraits &traits, PortableBrain *brain,
            TranslateReport *report)
        : d(desc), c(context), t(traits), b(*brain), r(*report),
          names(context)
    {
    }

    bool Run();

private:
    // Reporting.
    ReportEntry Entry(ElementKind kind, uint32_t index, const std::string &label,
                      const std::vector<ElementInfo> &infos, PortableRule rule,
                      const std::string &what, const std::string &why = {})
    {
        ReportEntry entry;
        entry.kind = kind;
        entry.index = index;
        entry.label = label;
        entry.id = infos.empty() && kind == ElementKind::Root
                       ? c.root.id
                       : (index < infos.size() ? infos[index].id
                                               : std::string());
        entry.what = what;
        entry.why = why;
        entry.rule = rule;
        return entry;
    }
    void Translated(ReportEntry e) { r.translated.push_back(std::move(e)); }
    void Dropped(ReportEntry e) { r.dropped.push_back(std::move(e)); }
    void Lossy(ReportEntry e) { r.lossy.push_back(std::move(e)); }

    const std::vector<ElementInfo> &OutputInfos() const { return c.outputs; }
    std::string OutputId(uint32_t o) const
    {
        return ElementId(c.outputs, o, d.outputs[o].label);
    }
    const std::map<std::string, std::string> &Hints(
        const std::vector<ElementInfo> &infos, uint32_t index) const
    {
        static const std::map<std::string, std::string> none;
        return index < infos.size() ? infos[index].hints : none;
    }

    // Passes.
    bool CheckIndices();
    void Feeds();
    uint32_t ParamFor(uint32_t slot);
    uint32_t ExternalParam(const std::string &id, const std::string &label,
                           const std::string &preferred);
    bool Extract(const DescRef &ref, bool wantBool, Expr *out,
                 std::set<uint32_t> *nodes, std::string *why, int depth);
    bool Guard(const DescRef &ref, Expr *out, std::set<uint32_t> *nodes,
               std::string *why);
    void Holders();
    void Machine();
    void Flatten(uint32_t machine, std::vector<uint32_t> chain);
    uint32_t LeafOf(uint32_t state) const;
    std::vector<uint32_t> CheckOrderAt(uint32_t state) const;
    void Outputs();
    void Inputs();
    void RuntimeOnly();
    void Nodes();
    void Slots();
    void Ids();

    const BrainDesc &d;
    const TranslateContext &c;
    const TargetTraits &t;
    PortableBrain &b;
    TranslateReport &r;
    Names names;

    std::vector<ParamFeed> feed;
    std::vector<uint32_t> feedChannel;
    std::vector<uint32_t> slotParam;
    std::set<uint32_t> nodesUsed;
    std::map<uint32_t, std::string> nodesFailed; // node -> why
    std::vector<brainXlate::Holders> holders;    // per output
    std::vector<uint32_t> childMachine;          // per state
    std::map<uint32_t, uint32_t> leafFlat;       // leaf desc state -> flat
};

bool
Builder::CheckIndices()
{
    const auto bad = [&](const std::string &what) {
        r.errors.push_back("the description is inconsistent: " + what);
        return false;
    };
    for (const auto &ch : d.channels)
        if (ch.slot != kNone && ch.slot >= d.slots.size())
            return bad("channel '" + ch.label + "' names a missing slot");
    for (const auto &st : d.states)
        if (st.machine >= d.machines.size())
            return bad("state '" + st.label + "' has no machine");
    for (const auto &tr : d.transitions)
        if (tr.to >= d.states.size() ||
            (tr.from != kNone && tr.from >= d.states.size()))
            return bad("transition '" + tr.label + "' names a missing state");
    for (const auto &m : d.machines)
        if (m.initialState != kNone && m.initialState >= d.states.size())
            return bad("machine '" + m.label + "' names a missing state");
    for (const auto &st : d.states)
        for (const auto *list : {&st.onEnter, &st.onUpdate, &st.onExit})
            for (uint32_t o : *list)
                if (o >= d.outputs.size())
                    return bad("state '" + st.label + "' names a missing output");
    const auto refOk = [&](const DescRef &ref) {
        if (ref.kind == DescRef::Kind::Slot)
            return ref.index < d.slots.size();
        if (ref.kind == DescRef::Kind::NodeOutput)
            return ref.index < d.nodes.size();
        return true;
    };
    for (const auto &n : d.nodes)
        for (const auto &in : n.inputs)
            if (!refOk(in))
                return bad("node '" + n.label + "' names a missing input");
    for (const auto &tr : d.transitions)
        if (!refOk(tr.guard))
            return bad("transition '" + tr.label + "' names a missing guard");
    for (const auto &o : d.outputs)
        for (const DescRef *ref : {&o.source, &o.weight, &o.trigger, &o.move,
                                   &o.rate, &o.param})
            if (!refOk(*ref))
                return bad("output '" + o.label + "' names a missing input");
    for (const auto &w : d.slotWrites)
        if (w.slot >= d.slots.size() || !refOk(w.source))
            return bad("a slot write names a missing slot");
    for (const auto &tap : d.taps)
        if (tap.slot != kNone && tap.slot >= d.slots.size())
            return bad("tap '" + tap.label + "' names a missing slot");
    for (const auto &s : d.sensors)
        if (s.resultSlot != kNone && s.resultSlot >= d.slots.size())
            return bad("sensor '" + s.label + "' names a missing slot");
    return true;
}

void
Builder::Feeds()
{
    feed.assign(d.slots.size(), ParamFeed::None);
    feedChannel.assign(d.slots.size(), kNone);
    slotParam.assign(d.slots.size(), kNone);
    const auto set = [&](uint32_t slot, ParamFeed f) {
        if (slot < feed.size() && feed[slot] == ParamFeed::None)
            feed[slot] = f;
    };
    for (uint32_t i = 0; i < d.channels.size(); ++i)
        if (d.channels[i].direction == brain::ChannelDirection::In &&
            d.channels[i].slot < feed.size()) {
            set(d.channels[i].slot, ParamFeed::Channel);
            feedChannel[d.channels[i].slot] = i;
        }
    for (const auto &tap : d.taps)
        set(tap.slot, ParamFeed::Tap);
    for (const auto &s : d.sensors)
        set(s.resultSlot, ParamFeed::Sensor);
    for (const auto &w : d.slotWrites)
        set(w.slot, ParamFeed::SlotWrite);
    set(d.manipHeldSlot, ParamFeed::Held);
}

uint32_t
Builder::ParamFor(uint32_t slot)
{
    if (slotParam[slot] != kNone)
        return slotParam[slot];
    const brain::SlotDesc &s = d.slots[slot];
    Param p;
    p.slot = slot;
    p.label = s.label;
    p.id = ElementId(c.slots, slot, s.label);
    std::string preferred = s.label;
    const size_t colon = preferred.find(".slot:");
    if (colon != std::string::npos)
        preferred = preferred.substr(colon + 6);
    p.name = names.Assign("BlackboardSlot", p.id, preferred);
    p.type = s.type;
    p.initial = s.initial;
    p.feed = feed[slot];
    p.channel = feedChannel[slot];
    p.external = p.feed != ParamFeed::Channel && p.feed != ParamFeed::None;
    slotParam[slot] = uint32_t(b.params.size());
    b.params.push_back(std::move(p));
    return slotParam[slot];
}

uint32_t
Builder::ExternalParam(const std::string &id, const std::string &label,
                       const std::string &preferred)
{
    Param p;
    p.label = label;
    p.id = id;
    p.name = names.Assign("BlackboardSlot", id, preferred);
    p.type = ValueType::Bool;
    p.initial = brain::Value::Bool(false);
    p.feed = ParamFeed::External;
    p.external = true;
    b.params.push_back(std::move(p));
    return uint32_t(b.params.size() - 1);
}

bool
Builder::Extract(const DescRef &ref, bool wantBool, Expr *out,
                 std::set<uint32_t> *nodes, std::string *why, int depth)
{
    if (depth > 64) {
        *why = "the condition is nested more than 64 deep";
        return false;
    }
    switch (ref.kind) {
    case DescRef::Kind::None:
        *out = wantBool ? Expr::Constant(false) : Expr::Float(0);
        return true;
    case DescRef::Kind::Const: {
        const brain::Value &v = ref.constant;
        if (wantBool) {
            if (v.type == ValueType::Bool || v.type == ValueType::Event) {
                *out = Expr::Constant(v.i != 0);
                return true;
            }
        } else if (v.type == ValueType::Float) {
            *out = Expr::Float(v.f[0]);
            return true;
        }
        *why = std::string("a constant of type ") + brain::ValueTypeName(v.type) +
               " where a " + (wantBool ? "bool" : "float") + " is needed";
        return false;
    }
    case DescRef::Kind::Slot: {
        const ValueType type = d.slots[ref.index].type;
        const bool isBool = type == ValueType::Bool || type == ValueType::Event;
        if (wantBool ? isBool : type == ValueType::Float) {
            *out = Expr::Parameter(ParamFor(ref.index));
            return true;
        }
        *why = "slot '" + d.slots[ref.index].label + "' is " +
               brain::ValueTypeName(type) + "; conditions compare floats "
               "and combine bools only";
        return false;
    }
    case DescRef::Kind::NodeOutput: break;
    }
    const brain::NodeDesc &node = d.nodes[ref.index];
    const brain::OpInfo *info = brain::FindOp(node.op);
    const auto input = [&](uint32_t i, bool asBool, Expr *e) {
        if (i < node.inputs.size() &&
            node.inputs[i].kind != DescRef::Kind::None)
            return Extract(node.inputs[i], asBool, e, nodes, why, depth + 1);
        const brain::Value v = info && i < info->inputCount
                                   ? info->inputDefaults[i]
                                   : brain::Value();
        *e = asBool ? Expr::Constant(v.i != 0) : Expr::Float(v.f[0]);
        return true;
    };
    static const std::map<std::string, CmpOp> compares = {
        {"compare.less", CmpOp::Less},
        {"compare.lessEqual", CmpOp::LessEqual},
        {"compare.greater", CmpOp::Greater},
        {"compare.greaterEqual", CmpOp::GreaterEqual},
        {"compare.equal", CmpOp::Equal},
        {"compare.notEqual", CmpOp::NotEqual},
    };
    static const std::map<std::string, Expr::Kind> logic = {
        {"bool.and", Expr::Kind::And},
        {"bool.or", Expr::Kind::Or},
        {"bool.xor", Expr::Kind::Xor},
    };
    bool ok = false;
    Expr a, e2;
    if (!info) {
        *why = "op '" + node.op + "' is not registered";
    } else if (!wantBool) {
        *why = "node '" + node.label + "' (" + node.op +
               ") computes a float; only slots and constants are compared";
    } else if (compares.count(node.op)) {
        ok = input(0, false, &a) && input(1, false, &e2);
        if (ok)
            *out = ExactCompare(compares.at(node.op), a, e2);
    } else if (logic.count(node.op)) {
        ok = input(0, true, &a) && input(1, true, &e2);
        if (ok)
            *out = Expr::Binary(logic.at(node.op), a, e2);
    } else if (node.op == "bool.not") {
        ok = input(0, true, &a);
        if (ok)
            *out = Expr::Unary(Expr::Kind::Not, a);
    } else if (node.op == "bool.fromEvent") {
        ok = input(0, true, out);
    } else {
        *why = "node '" + node.label + "' runs op '" + node.op +
               "', which is not a comparison or boolean logic";
    }
    if (ok)
        nodes->insert(ref.index);
    else if (!nodesFailed.count(ref.index))
        nodesFailed[ref.index] = *why;
    return ok;
}

bool
Builder::Guard(const DescRef &ref, Expr *out, std::set<uint32_t> *nodes,
               std::string *why)
{
    if (ref.kind == DescRef::Kind::None) {
        *out = Expr::Constant(true);
        return true;
    }
    return Extract(ref, true, out, nodes, why, 0);
}

void
Builder::Holders()
{
    holders.assign(d.outputs.size(), {});
    std::vector<bool> named(d.outputs.size(), false);
    for (uint32_t s = 0; s < d.states.size(); ++s) {
        const auto &st = d.states[s];
        for (const auto *list : {&st.onEnter, &st.onUpdate})
            for (uint32_t o : *list) {
                named[o] = true;
                auto &hold = holders[o].hold;
                if (std::find(hold.begin(), hold.end(), s) == hold.end())
                    hold.push_back(s);
            }
        for (uint32_t o : st.onExit) {
            named[o] = true;
            auto &exit = holders[o].onExit;
            if (std::find(exit.begin(), exit.end(), s) == exit.end())
                exit.push_back(s);
        }
    }
    for (uint32_t o = 0; o < d.outputs.size(); ++o)
        holders[o].always = !named[o];
}

std::vector<uint32_t>
Builder::CheckOrderAt(uint32_t state) const
{
    const uint32_t machine = d.states[state].machine;
    std::vector<uint32_t> order;
    for (uint32_t i = 0; i < d.transitions.size(); ++i) {
        const auto &tr = d.transitions[i];
        if (!tr.fromAny) {
            if (tr.from == state)
                order.push_back(i);
        } else if (d.states[tr.to].machine == machine && tr.to != state) {
            order.push_back(i);
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t x) {
        return d.transitions[a].priority > d.transitions[x].priority;
    });
    return order;
}

uint32_t
Builder::LeafOf(uint32_t state) const
{
    // Entering a state with a child machine enters the child's initial
    // state (resetOnEnter, or a first entry); history is reported lossy.
    for (int guard = 0; guard < 64 && childMachine[state] != kNone; ++guard) {
        const uint32_t init = d.machines[childMachine[state]].initialState;
        if (init == kNone)
            break;
        state = init;
    }
    return state;
}

void
Builder::Flatten(uint32_t machine, std::vector<uint32_t> chain)
{
    if (chain.size() > 64)
        return;
    for (uint32_t s = 0; s < d.states.size(); ++s) {
        if (d.states[s].machine != machine)
            continue;
        std::vector<uint32_t> next = chain;
        next.push_back(s);
        if (childMachine[s] != kNone) {
            b.machine.nestedDepth =
                std::max<uint32_t>(b.machine.nestedDepth, uint32_t(next.size()));
            Flatten(childMachine[s], next);
            continue;
        }
        FlatState flat;
        flat.label = d.states[s].label;
        flat.id = ElementId(c.states, s, flat.label);
        flat.name = names.Assign("State", flat.id, LabelTail(flat.label, int(next.size())));
        flat.chain = next;
        leafFlat[s] = uint32_t(b.machine.states.size());
        b.machine.states.push_back(std::move(flat));
    }
}

void
Builder::Machine()
{
    childMachine.assign(d.states.size(), kNone);
    for (uint32_t m = 0; m < d.machines.size(); ++m)
        if (d.machines[m].parentState != kNone &&
            d.machines[m].parentState < d.states.size())
            childMachine[d.machines[m].parentState] = m;

    // Which machines the entry machine reaches.
    std::vector<bool> reached(d.machines.size(), false);
    if (d.entryMachine != kNone && d.entryMachine < d.machines.size()) {
        std::vector<uint32_t> stack{d.entryMachine};
        while (!stack.empty()) {
            const uint32_t m = stack.back();
            stack.pop_back();
            if (reached[m])
                continue;
            reached[m] = true;
            for (uint32_t s = 0; s < d.states.size(); ++s)
                if (d.states[s].machine == m && childMachine[s] != kNone)
                    stack.push_back(childMachine[s]);
        }
    }
    for (uint32_t m = 0; m < d.machines.size(); ++m) {
        const auto &md = d.machines[m];
        if (!reached[m]) {
            Dropped(Entry(ElementKind::Machine, m, md.label, c.machines,
                          PortableRule::StateMachine, "not translated",
                          "not reached from brain:entry: the runtime never "
                          "runs it either"));
            continue;
        }
        Translated(Entry(ElementKind::Machine, m, md.label, c.machines,
                         PortableRule::StateMachine,
                         m == d.entryMachine
                             ? "the engine state machine"
                             : "flattened into the engine state machine"));
        if (md.maxTransitionsPerTick > 1)
            Lossy(Entry(ElementKind::Machine, m, md.label, c.machines,
                        PortableRule::StateMachine,
                        "maxTransitionsPerTick " +
                            std::to_string(md.maxTransitionsPerTick),
                        "chained transitions in one tick are not translated: "
                        "the engine takes at most one transition per tick"));
    }
    if (d.entryMachine == kNone || d.entryMachine >= d.machines.size())
        return;

    FlatMachine &fm = b.machine;
    fm.present = true;
    fm.desc = d.entryMachine;
    fm.label = d.machines[d.entryMachine].label;
    fm.id = ElementId(c.machines, d.entryMachine, fm.label);
    fm.name = names.Assign("StateMachine", fm.id, LabelTail(fm.label, 1));
    fm.maxTransitionsPerTick = 1;
    Flatten(d.entryMachine, {});
    if (fm.nestedDepth > 0)
        Lossy(Entry(ElementKind::Machine, d.entryMachine, fm.label, c.machines,
                    PortableRule::StateMachine, "nested machines flattened",
                    "the engine machine holds the leaf states; a nested "
                    "machine's transition on the very tick its parent state "
                    "is entered waits one tick (the runtime steps the child "
                    "machine on that tick), and nested cross-fades are one "
                    "cross-fade between leaves"));
    const uint32_t init = d.machines[d.entryMachine].initialState;
    if (init != kNone && leafFlat.count(LeafOf(init)))
        fm.initial = leafFlat[LeafOf(init)];

    for (uint32_t s = 0; s < d.states.size(); ++s) {
        if (!reached[d.states[s].machine])
            continue;
        const auto &st = d.states[s];
        if (childMachine[s] != kNone && !st.resetOnEnter)
            Lossy(Entry(ElementKind::State, s, st.label, c.states,
                        PortableRule::StateMachine, "resetOnEnter false",
                        "deep history of the nested machine is not kept: "
                        "re-entering starts at its initial state"));
        Translated(Entry(ElementKind::State, s, st.label, c.states,
                         PortableRule::StateMachine,
                         childMachine[s] != kNone
                             ? "flattened: its nested machine's states"
                             : "engine state"));
    }

    // Transitions per flat state, outer levels first.
    std::vector<bool> transitionUsed(d.transitions.size(), false);
    std::vector<std::string> transitionWhy(d.transitions.size());
    std::map<uint32_t, Expr> guards;
    std::map<uint32_t, uint32_t> externalGuards;
    fm.checkOrder.assign(fm.states.size(), {});
    for (uint32_t f = 0; f < fm.states.size(); ++f) {
        const FlatState &flat = fm.states[f];
        for (uint32_t level = 0; level < flat.chain.size(); ++level) {
            const uint32_t s = flat.chain[level];
            for (uint32_t ti : CheckOrderAt(s)) {
                const brain::TransitionDesc &tr = d.transitions[ti];
                transitionUsed[ti] = true;
                FlatTransition ft;
                ft.desc = ti;
                ft.from = f;
                const uint32_t leaf = LeafOf(tr.to);
                ft.to = leafFlat.count(leaf) ? leafFlat[leaf] : kNone;
                if (ft.to == kNone)
                    continue;
                ft.gate = s;
                ft.minTicks = Ticks(d.states[s].minDuration, d.tickRate);
                ft.depth = level;
                ft.blendTime = tr.mode == brain::BlendMode::Crossfade
                                   ? tr.blendTime
                                   : 0;
                ft.blendTicks = Ticks(tr.blendTime, d.tickRate);
                if (tr.mode != brain::BlendMode::Crossfade)
                    ft.blendTicks = 0;
                ft.curve = tr.curve;
                ft.mode = tr.mode;
                ft.interruptible = tr.interruptible;
                ft.label = tr.label;
                const std::string baseId =
                    ElementId(c.transitions, ti, tr.label);
                const bool copied = tr.fromAny || level + 1 < flat.chain.size();
                ft.id = copied ? baseId + "@" + flat.label : baseId;
                ft.name = names.Assign(
                    "Transition", ft.id,
                    LabelTail(tr.label, 2) +
                        (copied ? "_" + LabelTail(flat.label, 1) : ""));
                if (!guards.count(ti) && !externalGuards.count(ti)) {
                    Expr guard;
                    std::set<uint32_t> used;
                    std::string why;
                    if (Guard(tr.guard, &guard, &used, &why)) {
                        guards[ti] = guard;
                        nodesUsed.insert(used.begin(), used.end());
                    } else {
                        transitionWhy[ti] = why;
                        externalGuards[ti] = ExternalParam(
                            baseId + "#guard", tr.label + ".guard",
                            "guard_" + LabelTail(tr.label, 2));
                    }
                }
                if (guards.count(ti)) {
                    ft.guard = guards[ti];
                } else {
                    ft.externalGuard = true;
                    ft.guardParam = externalGuards[ti];
                    ft.guard = Expr::Parameter(ft.guardParam);
                }
                fm.checkOrder[f].push_back(uint32_t(fm.transitions.size()));
                fm.transitions.push_back(std::move(ft));
            }
        }
    }
    for (uint32_t ti = 0; ti < d.transitions.size(); ++ti) {
        const auto &tr = d.transitions[ti];
        if (!transitionUsed[ti]) {
            if (tr.to < d.states.size() && !reached[d.states[tr.to].machine])
                continue; // its machine is reported
            Dropped(Entry(ElementKind::Transition, ti, tr.label, c.transitions,
                          PortableRule::StateMachine, "not translated",
                          "no state it leaves is part of the machine"));
            continue;
        }
        std::string what = "engine transition";
        if (tr.blendTime > 0 && tr.mode == brain::BlendMode::Crossfade)
            what += ", cross-fade " + FormatNumber(tr.blendTime) + " s";
        Translated(Entry(ElementKind::Transition, ti, tr.label, c.transitions,
                         PortableRule::StateMachine, what));
        if (externalGuards.count(ti))
            Lossy(Entry(ElementKind::Transition, ti, tr.label, c.transitions,
                        PortableRule::LogicNode,
                        "condition is the external parameter '" +
                            b.params[externalGuards[ti]].name + "'",
                        transitionWhy[ti] + "; game code must set it"));
        if (tr.mode == brain::BlendMode::Inertialize)
            Lossy(Entry(ElementKind::Transition, ti, tr.label, c.transitions,
                        PortableRule::StateMachine, "inertialize blend",
                        "translated as an instant switch: inertialization "
                        "is a rig op the engine state machine does not "
                        "pulse"));
    }
}

void
Builder::Outputs()
{
    for (uint32_t o = 0; o < d.outputs.size(); ++o) {
        const brain::OutputDesc &out = d.outputs[o];
        const std::string id = OutputId(o);
        const auto rigName = [&](uint32_t input) {
            return input < c.rigInputNames.size()
                       ? c.rigInputNames[input]
                       : (input == kNone ? std::string("none")
                                         : "rig input " + std::to_string(input));
        };
        switch (out.kind) {
        case brain::OutputKind::LayerDrive: {
            PLayer layer;
            layer.output = o;
            layer.label = out.label;
            layer.id = id;
            layer.name = names.Assign("LayerDrive", id, LabelTail(out.label, 1));
            layer.value = out.value;
            layer.rangeMin = out.rangeMin;
            layer.rangeMax = out.rangeMax;
            layer.fadeTime = out.fadeTime;
            layer.fadeTicks = Ticks(out.fadeTime, d.tickRate);
            layer.rigInput = out.rigInput;
            layer.rigInputName = rigName(out.rigInput);
            layer.holders = holders[o];
            if (out.source.kind == DescRef::Kind::Slot &&
                d.slots[out.source.index].type == ValueType::Float)
                layer.sourceParam = ParamFor(out.source.index);
            else if (out.source.kind != DescRef::Kind::None)
                Lossy(Entry(ElementKind::LayerDrive, o, out.label, c.outputs,
                            PortableRule::LayerDrive, "source",
                            "a source that is not a float slot is not "
                            "translated; the constant brain:value is used"));
            layer.hasClip = out.clipTimeInput != kNone;
            if (layer.hasClip)
                Lossy(Entry(ElementKind::LayerDrive, o, out.label, c.outputs,
                            PortableRule::LayerDrive, "clip playback",
                            "the clip must be baked to an engine animation; "
                            "brain clip time, rate, loop mode, sync group and "
                            "blend-space parameter are not translated"));
            // The rig is the limit.
            std::string object, why;
            const uint8_t kind = out.rigInput == kNone ? out.clipWeightHostKind
                                                       : out.hostKind;
            const bool maps =
                t.rig && CheckRigTarget(*t.rig, out.kind, out.targetKind, kind,
                                        Hints(c.outputs, o), &object, &why);
            if (!maps && t.rig) {
                Dropped(Entry(ElementKind::LayerDrive, o, out.label, c.outputs,
                              PortableRule::RigBinding, "not translated",
                              why + " (target " + layer.rigInputName + ")"));
                r.runPathRequired.push_back("LayerDrive '" + out.label +
                                            "': " + layer.rigInputName);
                break;
            }
            Translated(Entry(ElementKind::LayerDrive, o, out.label, c.outputs,
                             PortableRule::LayerDrive,
                             object + " '" + layer.name + "'"));
            b.layers.push_back(std::move(layer));
            break;
        }
        case brain::OutputKind::Event: {
            PEvent event;
            event.output = o;
            event.label = out.label;
            event.id = id;
            event.name = names.Assign("Event", id, LabelTail(out.label, 1));
            event.edge = out.edge;
            event.window = out.window;
            event.windowTicks = Ticks(out.window, d.tickRate);
            event.holders = holders[o];
            std::set<uint32_t> used;
            std::string why;
            if (out.trigger.kind != DescRef::Kind::None &&
                Guard(out.trigger, &event.trigger, &used, &why)) {
                nodesUsed.insert(used.begin(), used.end());
            } else {
                if (out.trigger.kind == DescRef::Kind::None)
                    why = "the event has no trigger";
                event.externalTrigger = true;
                event.triggerParam = ExternalParam(
                    id + "#trigger", out.label + ".trigger",
                    "trigger_" + LabelTail(out.label, 1));
                event.trigger = Expr::Parameter(event.triggerParam);
                Lossy(Entry(ElementKind::Event, o, out.label, c.outputs,
                            PortableRule::LogicNode,
                            "trigger is the external parameter '" +
                                b.params[event.triggerParam].name + "'",
                            why + "; game code must set it"));
            }
            for (uint32_t slot : out.payloadSlots)
                if (slot < d.slots.size())
                    event.payload.push_back(ParamFor(slot));
            Translated(Entry(ElementKind::Event, o, out.label, c.outputs,
                             PortableRule::BrainEvent,
                             "engine event '" + event.name + "'"));
            b.events.push_back(std::move(event));
            break;
        }
        case brain::OutputKind::Locomotion: {
            if (out.mode != brain::LocomotionMode::Capsule &&
                out.mode != brain::LocomotionMode::RootMotion) {
                const char *mode = out.mode == brain::LocomotionMode::Procedural
                                       ? "procedural"
                                       : "learned";
                Dropped(Entry(ElementKind::Locomotion, o, out.label, c.outputs,
                              PortableRule::Locomotion, "not translated",
                              std::string(mode) +
                                  " gaits run as rigExec ops; only capsule "
                                  "and rootMotion translate"));
                r.runPathRequired.push_back(
                    "Locomotion '" + out.label + "': " + mode +
                    " gait op on " + rigName(out.rootInput));
                break;
            }
            PLocomotion loco;
            loco.output = o;
            loco.label = out.label;
            loco.id = id;
            loco.name = names.Assign("Locomotion", id, LabelTail(out.label, 1));
            loco.mode = out.mode;
            loco.maxSpeed = out.maxSpeed;
            loco.maxAccel = out.maxAccel;
            loco.turnRate = out.turnRate;
            loco.holders = holders[o];
            if (out.move.kind == DescRef::Kind::Slot)
                loco.moveParam = ParamFor(out.move.index);
            Translated(Entry(ElementKind::Locomotion, o, out.label, c.outputs,
                             PortableRule::Locomotion,
                             out.mode == brain::LocomotionMode::Capsule
                                 ? "engine movement component (capsule)"
                                 : "engine root motion"));
            if (out.mode == brain::LocomotionMode::RootMotion)
                Lossy(Entry(ElementKind::Locomotion, o, out.label, c.outputs,
                            PortableRule::Locomotion, "rootMotion",
                            "the engine applies the animation's root motion; "
                            "the brain's move slot, maxSpeed and maxAccel do "
                            "not limit it"));
            b.locomotion.push_back(std::move(loco));
            break;
        }
        case brain::OutputKind::RigBinding: {
            PRigTarget target;
            target.output = o;
            target.label = out.label;
            target.id = id;
            target.name = names.Assign("RigBinding", id, LabelTail(out.label, 1));
            target.kind = out.kind;
            target.targetKind = out.targetKind;
            target.rigInput = out.rigInput;
            target.rigInputName = rigName(out.rigInput);
            target.hostKind = out.hostKind;
            target.holders = holders[o];
            std::string object, why;
            target.maps =
                t.rig && CheckRigTarget(*t.rig, out.kind, out.targetKind,
                                        out.hostKind, Hints(c.outputs, o),
                                        &object, &why);
            if (!target.maps) {
                Dropped(Entry(ElementKind::RigBinding, o, out.label, c.outputs,
                              PortableRule::RigBinding, "not translated",
                              why + " (target " + target.rigInputName + ")"));
                r.runPathRequired.push_back("RigBinding '" + out.label +
                                            "': " + target.rigInputName);
                break;
            }
            target.engineObject = object;
            if (out.source.kind == DescRef::Kind::Slot)
                target.sourceParam = ParamFor(out.source.index);
            Translated(Entry(ElementKind::RigBinding, o, out.label, c.outputs,
                             PortableRule::RigBinding,
                             object + " for " + target.rigInputName));
            Lossy(Entry(ElementKind::RigBinding, o, out.label, c.outputs,
                        PortableRule::RigBinding, "value path",
                        std::string("the engine object reads the source ") +
                            (target.sourceParam != kNone
                                 ? "parameter '" +
                                       b.params[target.sourceParam].name + "'"
                                 : "(not a slot: not translated)") +
                            "; weight blending, smoothing and holdOnExit are "
                            "not translated"));
            b.rigTargets.push_back(std::move(target));
            break;
        }
        }
    }
}

void
Builder::Inputs()
{
    // Sources.
    for (uint32_t s = 0; s < d.sources.size(); ++s) {
        const auto &src = d.sources[s];
        if (src.upstream) {
            Dropped(Entry(ElementKind::Source, s, src.label, c.sources,
                          PortableRule::NotInTable, "not translated",
                          "brain:upstream (a mind feeding this body) is "
                          "runtime-only; the engine's own AI writes the "
                          "actions instead"));
            continue;
        }
        Translated(Entry(ElementKind::Source, s, src.label, c.sources,
                         PortableRule::NotInTable,
                         "the engine's input (actions and parameters)"));
    }
    if (d.sources.size() > 1)
        Lossy(Entry(ElementKind::Source, 0, d.sources[0].label, c.sources,
                    PortableRule::NotInTable, "arbitration",
                    "several sources: priority and arbitration between them "
                    "are not translated; whoever writes an action last wins"));

    // Contexts.
    for (uint32_t i = 0; i < c.inputContexts.size(); ++i) {
        const InputContextInfo &info = c.inputContexts[i];
        PContext ctx;
        ctx.label = info.label;
        ctx.id = info.info.id.empty() ? "label:" + info.label : info.info.id;
        ctx.name = names.Assign("InputContext", ctx.id, LabelTail(info.label, 1));
        ctx.priority = info.priority;
        ctx.consumes = info.consumes;
        ctx.active = info.active;
        b.contexts.push_back(std::move(ctx));
    }

    // Actions from In channels; Out channels publish parameters.
    std::vector<uint32_t> actionOf(d.channels.size(), kNone);
    for (uint32_t ch = 0; ch < d.channels.size(); ++ch) {
        const auto &cd = d.channels[ch];
        const std::string id = ElementId(c.channels, ch, cd.label);
        if (cd.direction == brain::ChannelDirection::Out) {
            if (cd.slot != kNone) {
                const uint32_t p = ParamFor(cd.slot);
                Translated(Entry(ElementKind::Channel, ch, cd.label, c.channels,
                                 PortableRule::Input,
                                 "published as parameter '" + b.params[p].name +
                                     "'"));
            }
            continue;
        }
        if (cd.type == ValueType::Quatf) {
            Dropped(Entry(ElementKind::Channel, ch, cd.label, c.channels,
                          PortableRule::Input, "not translated",
                          "a quatf intent has no input action type"));
            if (cd.slot != kNone)
                ParamFor(cd.slot);
            continue;
        }
        PAction action;
        action.channel = ch;
        action.label = cd.label;
        action.id = id;
        action.name = names.Assign("IntentChannel", id, cd.label);
        action.type = cd.type;
        action.semantic = cd.semantic;
        action.hasRange = cd.hasRange;
        action.rangeMin = cd.rangeMin;
        action.rangeMax = cd.rangeMax;
        action.defaultValue = cd.hasDefault ? cd.defaultValue
                                            : brain::Value::Zero(cd.type);
        if (cd.slot != kNone)
            action.param = ParamFor(cd.slot);
        actionOf[ch] = uint32_t(b.actions.size());
        Translated(Entry(ElementKind::Channel, ch, cd.label, c.channels,
                         PortableRule::Input,
                         "input action '" + action.name + "'"));
        b.actions.push_back(std::move(action));
    }
    for (uint32_t i = 0; i < c.inputContexts.size(); ++i) {
        const uint32_t ch = c.inputContexts[i].activeWhen;
        if (ch < d.channels.size() && d.channels[ch].slot != kNone)
            b.contexts[i].activeWhenParam = ParamFor(d.channels[ch].slot);
    }

    // Input maps and their bindings.
    for (uint32_t m = 0; m < c.inputMaps.size(); ++m) {
        const InputMapInfo &map = c.inputMaps[m];
        ReportEntry mapEntry;
        mapEntry.kind = ElementKind::InputMap;
        mapEntry.index = m;
        mapEntry.label = map.label;
        mapEntry.id = map.info.id;
        mapEntry.rule = PortableRule::Input;
        mapEntry.what = std::to_string(map.bindings.size()) +
                        " binding(s) on input actions";
        Translated(mapEntry);
        for (const InputBindingInfo &binding : map.bindings) {
            ReportEntry entry = mapEntry;
            entry.kind = ElementKind::InputBinding;
            entry.label = map.label + ":" + binding.name;
            if (binding.channel >= d.channels.size() ||
                actionOf[binding.channel] == kNone) {
                entry.what = "not translated";
                entry.why = "its channel is not an input action";
                Dropped(entry);
                continue;
            }
            PBinding pb;
            pb.name = binding.name;
            pb.device = binding.device;
            pb.trigger = binding.trigger;
            pb.deadzone = binding.deadzone;
            pb.holdTime = binding.holdTime;
            pb.tapTime = binding.tapTime;
            pb.modifiers = binding.modifiers;
            pb.context = binding.context;
            b.actions[actionOf[binding.channel]].bindings.push_back(pb);
        }
    }
}

void
Builder::RuntimeOnly()
{
    for (uint32_t i = 0; i < d.taps.size(); ++i) {
        const auto &tap = d.taps[i];
        std::string why = "rig feedback (taps) is runtime-only";
        if (tap.slot < d.slots.size())
            why += "; slot '" + d.slots[tap.slot].label +
                   "' becomes a parameter game code writes";
        Dropped(Entry(ElementKind::Tap, i, tap.label, c.taps,
                      PortableRule::RuntimeOnly, "not translated", why));
    }
    for (uint32_t i = 0; i < d.sensors.size(); ++i)
        Dropped(Entry(ElementKind::Sensor, i, d.sensors[i].label, c.sensors,
                      PortableRule::RuntimeOnly, "not translated",
                      "sensor queries are runtime-only; the result slot "
                      "becomes a parameter game code writes"));
    for (uint32_t i = 0; i < d.goals.size(); ++i)
        Dropped(Entry(ElementKind::Goal, i, d.goals[i].label, c.goals,
                      PortableRule::RuntimeOnly, "not translated",
                      "utility goals are runtime-only; the states they force "
                      "are entered only by transitions"));
    for (uint32_t i = 0; i < d.safeties.size(); ++i)
        Dropped(Entry(ElementKind::Safety, i, d.safeties[i].label, c.safeties,
                      PortableRule::RuntimeOnly, "not translated",
                      "Safety guards robot hardware; runtime-only"));
    for (uint32_t i = 0; i < d.bridges.size(); ++i)
        Dropped(Entry(ElementKind::HardwareBridge, i, d.bridges[i].label,
                      c.bridges, PortableRule::RuntimeOnly, "not translated",
                      "hardware bridges are runtime-only"));
    for (uint32_t i = 0; i < d.inertializers.size(); ++i)
        Dropped(Entry(ElementKind::Inertializer, i, d.inertializers[i].label,
                      c.inertializers, PortableRule::NotInTable,
                      "not translated",
                      "a rig inertialize op; the engine blends its own way"));
    for (uint32_t i = 0; i < c.interactionPoints.size(); ++i) {
        ReportEntry entry;
        entry.kind = ElementKind::InteractionPoint;
        entry.index = i;
        entry.label = c.interactionPoints[i];
        entry.what = "not translated";
        entry.why = "interaction points are runtime-only";
        entry.rule = PortableRule::RuntimeOnly;
        Dropped(entry);
    }
    for (uint32_t i = 0; i < d.slotWrites.size(); ++i) {
        const auto &w = d.slotWrites[i];
        Dropped(Entry(ElementKind::SlotWrite, i,
                      w.slot < d.slots.size() ? d.slots[w.slot].label
                                              : std::string("?"),
                      c.slotWrites, PortableRule::LogicNode, "not translated",
                      "logic writing the blackboard is runtime-only (LogicNode "
                      "translates to transition conditions only); the slot "
                      "becomes a parameter game code writes"));
    }
    if (d.manipHeldSlot != kNone)
        Dropped(Entry(ElementKind::Root, 0, d.label, {},
                      PortableRule::NotInTable, "brain:manip:heldSlot",
                      "direct manipulation is a DCC feature"));
}

void
Builder::Nodes()
{
    for (uint32_t n = 0; n < d.nodes.size(); ++n) {
        const auto &node = d.nodes[n];
        if (nodesUsed.count(n)) {
            Translated(Entry(ElementKind::Node, n, node.label, c.nodes,
                             PortableRule::LogicNode,
                             "part of a condition (" + node.op + ")"));
            continue;
        }
        std::string why;
        const auto failed = nodesFailed.find(n);
        if (failed != nodesFailed.end())
            why = failed->second;
        else
            why = "op '" + node.op + "' feeds no transition condition or "
                  "event trigger";
        Dropped(Entry(ElementKind::Node, n, node.label, c.nodes,
                      PortableRule::LogicNode, "not translated", why));
    }
}

void
Builder::Slots()
{
    // Every slot is a parameter: Blackboard keys, Animator parameters,
    // AnimationTree parameters.
    for (uint32_t s = 0; s < d.slots.size(); ++s)
        ParamFor(s);
    for (uint32_t s = 0; s < d.slots.size(); ++s) {
        const Param &p = b.params[slotParam[s]];
        Translated(Entry(ElementKind::Slot, s, d.slots[s].label, c.slots,
                         PortableRule::Blackboard,
                         "parameter '" + p.name + "' (" +
                             brain::ValueTypeName(p.type) +
                             (p.external ? ", written by game code: fed by " +
                                               std::string(ParamFeedName(p.feed))
                                         : std::string()) +
                             ")"));
        if (d.slots[s].merge != brain::MergeRule::None)
            Lossy(Entry(ElementKind::Slot, s, d.slots[s].label, c.slots,
                        PortableRule::Blackboard, "merge rule",
                        "several writers merging in one tick is not "
                        "translated; the last write wins"));
    }
    if (!d.slots.empty()) {
        ReportEntry entry = Entry(ElementKind::Slot, 0, "(every slot)", {},
                                  PortableRule::Blackboard, "slot metadata",
                                  "slot timestamps and confidence are dropped");
        entry.id.clear();
        Lossy(entry);
    }
}

void
Builder::Ids()
{
    // Reserve the names a previous export gave, so new elements cannot
    // take them.
    const auto reserve = [&](const char *space,
                             const std::vector<ElementInfo> &infos) {
        for (const ElementInfo &info : infos)
            if (!info.id.empty())
                names.Reserve(space, info.id);
    };
    reserve("BlackboardSlot", c.slots);
    reserve("State", c.states);
    reserve("StateMachine", c.machines);
    reserve("LayerDrive", c.outputs);
    reserve("Event", c.outputs);
    reserve("Locomotion", c.outputs);
    reserve("RigBinding", c.outputs);
    reserve("IntentChannel", c.channels);
    if (c.hasPrevious)
        for (const ManifestEntry &entry : c.previous.entries)
            if (entry.kind == "Transition" || entry.kind == "InputContext" ||
                entry.kind == "BlackboardSlot")
                names.Reserve(entry.kind, entry.id);

    // Missing ids.
    const auto check = [&](ElementKind kind, const std::vector<ElementInfo> &infos,
                           size_t count, const auto &labelOf) {
        for (uint32_t i = 0; i < count; ++i)
            if (i >= infos.size() || infos[i].id.empty()) {
                ReportEntry entry;
                entry.kind = kind;
                entry.index = i;
                entry.label = labelOf(i);
                entry.what = "no brain:id";
                entry.why = "a re-export matches it by its label instead, so "
                            "a rename makes a new engine object";
                entry.rule = PortableRule::StableIds;
                Lossy(entry);
            }
    };
    check(ElementKind::Machine, c.machines, d.machines.size(),
          [&](uint32_t i) { return d.machines[i].label; });
    check(ElementKind::State, c.states, d.states.size(),
          [&](uint32_t i) { return d.states[i].label; });
    check(ElementKind::Transition, c.transitions, d.transitions.size(),
          [&](uint32_t i) { return d.transitions[i].label; });
    check(ElementKind::Channel, c.channels, d.channels.size(),
          [&](uint32_t i) { return d.channels[i].label; });
    for (uint32_t o = 0; o < d.outputs.size(); ++o) {
        if (o < c.outputs.size() && !c.outputs[o].id.empty())
            continue;
        static const ElementKind kinds[4] = {
            ElementKind::RigBinding, ElementKind::LayerDrive,
            ElementKind::Event, ElementKind::Locomotion};
        ReportEntry entry;
        entry.kind = kinds[uint8_t(d.outputs[o].kind) & 3];
        entry.index = o;
        entry.label = d.outputs[o].label;
        entry.what = "no brain:id";
        entry.why = "a re-export matches it by its label instead, so a "
                    "rename makes a new engine object";
        entry.rule = PortableRule::StableIds;
        Lossy(entry);
    }
    if (c.root.id.empty()) {
        ReportEntry entry;
        entry.kind = ElementKind::Root;
        entry.label = d.label;
        entry.what = "no brain:id";
        entry.why = "the export manifest is keyed by the label instead";
        entry.rule = PortableRule::StableIds;
        Lossy(entry);
    }
}

bool
Builder::Run()
{
    r.brain = d.label;
    r.brainId = c.root.id;
    if (!CheckIndices())
        return false;
    b.label = d.label;
    b.id = c.root.id.empty() ? "label:" + d.label : c.root.id;
    b.tickRate = d.tickRate;
    b.upAxis = c.upAxis;
    b.metersPerUnit = c.metersPerUnit;
    b.name = Identifier(LabelTail(d.label, 2));

    Ids();
    Feeds();
    Holders();
    Slots();
    Machine();
    Outputs();
    Inputs();
    RuntimeOnly();
    Nodes();

    Translated(Entry(ElementKind::Root, 0, d.label, {}, PortableRule::StateMachine,
                     "fixed step " + FormatNumber(d.tickRate) + " Hz"));
    const AxisMap map = AxisMapFor(t.engine, c.upAxis, c.metersPerUnit);
    r.notes.push_back("conventions: stage upAxis " + c.upAxis +
                      ", metersPerUnit " + FormatNumber(c.metersPerUnit) +
                      (c.stageMetricsKnown ? "" : " (not authored: fallback)") +
                      "; " + t.engine + " " + DescribeAxisMap(map));
    if (!c.stageMetricsKnown) {
        ReportEntry entry = Entry(ElementKind::Root, 0, d.label, {},
                                  PortableRule::Conventions,
                                  "stage metrics",
                                  "the stage does not author both upAxis "
                                  "and metersPerUnit and no override was "
                                  "given; USD's fallbacks are used (Y-up, "
                                  "0.01 m per unit for metersPerUnit)");
        Lossy(entry);
    }
    return true;
}

} // namespace

bool
BuildPortable(const brain::BrainDesc &desc, const TranslateContext &context,
              const TargetTraits &traits, PortableBrain *brain,
              TranslateReport *report)
{
    Builder builder(desc, context, traits, brain, report);
    return builder.Run();
}

} // namespace brainXlate
