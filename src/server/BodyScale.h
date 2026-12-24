#pragma once
// The body sizes and body (B6 / B15) someone picked on the Avatar page. Sizes are whole
// percents (100 = normal). The same as worker/bodyscale.js.
#include <nlohmann/json.hpp>
#include <algorithm>

namespace BodyScaleRules {

// Puts "scale" and "rig" on `out` from the avatar being saved (`sent`). An app from before
// there were sizes doesn't send any: then what was saved before (`was`) is kept. Only what
// isn't normal is stored.
inline void choose(const nlohmann::json& sent, const nlohmann::json& was, nlohmann::json& out) {
    using nlohmann::json;
    struct Limit { const char* key; long long min, max, normal; };
    static constexpr Limit kLimits[] = {{"height", 90, 105, 100}, {"width", 70, 100, 100}, {"depth", 70, 100, 100},
                                        {"head", 95, 100, 100},   {"bodyType", 0, 100, 0}, {"proportion", 0, 100, 0}};
    auto field = [](const json& j, const char* k) { return j.is_object() && j.contains(k) ? j[k] : json(); };
    const json now = field(sent, "scale"), from = now.is_object() ? now : field(was, "scale");
    json scale = json::object();
    for (const Limit& l : kLimits) {
        const json v = field(from, l.key);
        const long long n = v.is_number_integer() ? std::clamp(v.get<long long>(), l.min, l.max) : l.normal;
        if (n != l.normal) scale[l.key] = n;
    }
    if (!scale.empty()) out["scale"] = scale;
    json rig = field(sent, "rig");
    if (rig != "B6" && rig != "B15") rig = field(was, "rig");
    if (rig == "B15") out["rig"] = "B15";
}

} // namespace BodyScaleRules
