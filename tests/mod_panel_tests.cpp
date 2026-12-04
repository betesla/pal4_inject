#include <cstdlib>
#include <iostream>
#include <string>

#include "../src/mods/panel.h"

namespace {
bool Check(bool result, const char* message) {
    if (result) return true;
    std::cerr << message << '\n';
    return false;
}
}  // namespace

int main() {
    using nlohmann::json;
    const auto panel = json::parse(R"json([
      {"title":"Controls","fields":[
        {"id":"volume","type":"slider","default":100,"min":0,"max":300,"live":true},
        {"id":"sensitivity","type":"float","default":1.25,"min":0.5,"max":3.0},
        {"id":"feature","type":"bool","default":false},
        {"id":"preset","type":"enum","default":"native","options":[
          {"value":"native","label":"Native"},{"value":"wide","label":"Wide"}]},
        {"id":"author","type":"text","default":"","max_length":64},
        {"id":"shortcut","type":"keybind","default":"Ctrl+F8"}
      ]}
    ])json");
    std::string error;
    bool passed = Check(pal4::mods::ValidatePanelSchema(panel, error), "valid config schema rejected");
    const auto migrated = pal4::mods::ResolvePanelValues(
        panel, json{{"volume", 130}, {"feature", true}, {"preset", "retired"}, {"obsolete", 7}});
    passed &= Check(migrated.size() == 6 && migrated["volume"] == 130 &&
                    migrated["feature"] == true && migrated["sensitivity"] == 1.25 &&
                    migrated["preset"] == "native" && !migrated.contains("obsolete"),
                    "settings resolution failed to preserve compatible fields");
    passed &= Check(pal4::mods::IsLivePanelField(panel, "volume") &&
                    !pal4::mods::IsLivePanelField(panel, "sensitivity"),
                    "live/restart classification mismatch");
    passed &= Check(!pal4::mods::ValidatePanelValue(panel, "volume", 301, error) &&
                    !pal4::mods::ValidatePanelValue(panel, "volume", "100", error) &&
                    !pal4::mods::ValidatePanelValue(panel, "volume", 1.5, error) &&
                    !pal4::mods::ValidatePanelValue(panel, "unknown", false, error) &&
                    pal4::mods::ValidatePanelValue(panel, "preset", "wide", error),
                    "panel validation did not enforce field type and options");
    auto malformed = panel;
    malformed[0]["fields"].push_back(malformed.at(0).at("fields").at(0));
    passed &= Check(!pal4::mods::ValidatePanelSchema(malformed, error), "duplicate field accepted");
    malformed = panel;
    malformed[0]["fields"][0]["max"] = 10;
    passed &= Check(!pal4::mods::ValidatePanelSchema(malformed, error), "invalid default accepted");
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
