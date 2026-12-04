#include "widescreen_ui_profiles.h"

#include <cmath>
#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "feature_providers.h"

namespace pal4::inject {
namespace {

using Mode = WidescreenUiHorizontalMode;
using Policy = WidescreenUiPillarboxPolicy;

static_assert(static_cast<int>(Mode::preserve) == 0 && static_cast<int>(Mode::left_edge) == 1 &&
              static_cast<int>(Mode::right_edge) == 2 && static_cast<int>(Mode::stretch_between_edges) == 3 &&
              static_cast<int>(Mode::offset_by_padding_factor) == 4);
static_assert(static_cast<int>(Policy::unchanged) == 0 && static_cast<int>(Policy::preserve) == 1 &&
              static_cast<int>(Policy::remove) == 2);

struct ProfileView {
    std::deque<std::string> names;
    std::vector<std::vector<WidescreenUiWindowRule>> rules;
    std::vector<WidescreenUiProfile> profiles;

    std::string_view CopyName(const char* name) {
        return name && *name ? std::string_view(names.emplace_back(name)) : std::string_view{};
    }
};

std::unique_ptr<const ProfileView> ReadProfiles(const Pal4WidescreenV1& provider) {
    auto view = std::make_unique<ProfileView>();
    const auto count = provider.profile_count();
    view->profiles.reserve(count);
    view->rules.resize(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        Pal4WideProfileV1 item{};
        if (!provider.profile(index, &item) || !item.id || !*item.id || !item.root || !*item.root ||
            item.pillarbox < static_cast<int>(Policy::unchanged) ||
            item.pillarbox > static_cast<int>(Policy::remove)) {
            return nullptr;
        }
        auto& rules = view->rules[index];
        rules.reserve(item.rule_count);
        for (std::uint32_t rule_index = 0; rule_index < item.rule_count; ++rule_index) {
            Pal4WideRuleV1 rule{};
            if (!provider.rule(index, rule_index, &rule) || !rule.debug_name || !*rule.debug_name ||
                !rule.window_name || !*rule.window_name || rule.horizontal_mode < static_cast<int>(Mode::preserve) ||
                rule.horizontal_mode > static_cast<int>(Mode::offset_by_padding_factor) ||
                !std::isfinite(rule.horizontal_padding_factor) || !std::isfinite(rule.widescreen_y_offset)) {
                return nullptr;
            }
            rules.push_back({view->CopyName(rule.debug_name), view->CopyName(rule.window_name),
                view->CopyName(rule.fallback_window), static_cast<Mode>(rule.horizontal_mode),
                rule.allow_outside_parent != 0, rule.horizontal_padding_factor, rule.widescreen_y_offset,
                rule.managed_by_four_party != 0});
        }
        view->profiles.push_back({view->CopyName(item.id), view->CopyName(item.root),
            static_cast<Policy>(item.pillarbox), rules.data(), rules.size()});
    }
    return view;
}

}  // namespace

bool WidescreenUiWindowNameMatches(
    const std::string_view actual,
    const std::string_view expected_leaf) noexcept {
    if (actual == expected_leaf) {
        return true;
    }
    return actual.size() > expected_leaf.size() &&
        actual[actual.size() - expected_leaf.size() - 1] == '/' &&
        actual.ends_with(expected_leaf);
}

const WidescreenUiProfile* GetWidescreenUiProfiles(std::size_t* const count) noexcept {
    if (count) {
        *count = 0;
    }
    const auto* const provider = WidescreenProvider();
    if (!provider) {
        return nullptr;
    }
    try {
        // The provider is selected at startup. HUD state uses the address of
        // each rule as its key, so this read-only snapshot stays in place.
        static const auto profiles = ReadProfiles(*provider);
        if (!profiles || profiles->profiles.empty()) {
            return nullptr;
        }
        if (count) {
            *count = profiles->profiles.size();
        }
        return profiles->profiles.data();
    } catch (...) {
        return nullptr;
    }
}

const WidescreenUiProfile* FindWidescreenUiProfileByRootName(
    const std::string_view name) noexcept {
    std::size_t count = 0;
    const auto* const profiles = GetWidescreenUiProfiles(&count);
    for (std::size_t index = 0; index < count; ++index) {
        if (WidescreenUiWindowNameMatches(name, profiles[index].trigger_window_name)) {
            return &profiles[index];
        }
    }
    return nullptr;
}

}  // namespace pal4::inject
