// vr_game_probe.h - finds a gauge (the ink tank, the special gauge) among the floats of the player object by
// how it moves with the player's actions. The addresses are not known for this version, so first-person VR
// learns them while the player plays: the ink tank falls while firing and refills in squid form; the special
// gauge rises while firing and holds still otherwise. RBREW_VR_INK_FIELD / RBREW_VR_SPECIAL_FIELD skip the
// search once a field is known (the log prints it).
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rbrew_vr {

struct GaugeRules {
    int hits = 40;         // agreeing moves before a field is chosen
    int misses_per = 5;    // at most one disagreeing move per this many agreeing ones
    bool both_ways = true; // the field must also have moved the other way (a tank refills)
};

class GaugeProbe {
public:
    // How the gauge should move between this sample and the previous one.
    enum class Expect { Any, Falls, Rises, Holds };
    using Rules = GaugeRules;

    explicit GaugeProbe(GaugeRules rules = {}) : m_rules(rules) {}

    void resize(size_t count) {
        m_fields.assign(count, Field{});
        m_found = -1;
    }
    size_t size() const { return m_fields.size(); }
    // Forget one field (its memory moved).
    void forget(size_t index) {
        if (index < m_fields.size()) m_fields[index] = Field{};
        if (int(index) == m_found) m_found = -1;
    }
    void exclude(int index) { m_excluded = index; }

    void sample(const float* values, Expect expect) {
        if (m_found >= 0) return;
        int best = -1, best_hits = 0;
        bool tie = false;
        for (size_t i = 0; i < m_fields.size(); ++i) {
            Field& f = m_fields[i];
            if (f.dead) continue;
            const float v = values[i];
            if (!std::isfinite(v) || v < -0.001f || v > 100.001f) {
                f.dead = true;
                continue;
            }
            if (f.has_last) {
                const float delta = v - f.last;
                const bool moved = std::fabs(delta) > 1e-5f;
                if (moved) {
                    f.fell = f.fell || delta < 0;
                    f.rose = f.rose || delta > 0;
                }
                switch (expect) {
                case Expect::Falls:
                    if (moved) ++(delta < 0 ? f.hits : f.misses);
                    break;
                case Expect::Rises:
                    if (moved) ++(delta > 0 ? f.hits : f.misses);
                    break;
                case Expect::Holds:
                    if (moved) ++f.misses;
                    break;
                case Expect::Any: break;
                }
            }
            f.last = v;
            f.has_last = true;
            f.top = std::fmax(f.top, v);
            if (int(i) == m_excluded || f.hits < m_rules.hits || f.misses * m_rules.misses_per > f.hits) continue;
            if (m_rules.both_ways && !(f.fell && f.rose)) continue;
            if (f.hits > best_hits) {
                best = int(i);
                best_hits = f.hits;
                tie = false;
            } else if (f.hits == best_hits) {
                tie = true;
            }
        }
        if (best >= 0 && !tie) m_found = best;
    }

    int found() const { return m_found; }
    void force(int index) {
        if (index >= 0 && size_t(index) < m_fields.size()) m_found = index;
    }
    // Full scale of a field: 1 or 100, from the largest value seen.
    float scale(int index) const {
        return index >= 0 && size_t(index) < m_fields.size() && m_fields[index].top > 1.001f ? 100.0f : 1.0f;
    }

private:
    struct Field {
        float last = 0, top = 0;
        int hits = 0, misses = 0;
        bool has_last = false, dead = false, fell = false, rose = false;
    };
    Rules m_rules;
    std::vector<Field> m_fields;
    int m_found = -1, m_excluded = -1;
};

} // namespace rbrew_vr
