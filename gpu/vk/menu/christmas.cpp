// (Longshot Trinity) The Christmas event's rows on the Gameplay tab (gpu/vk/vk_festive.cpp), on the PS5 alone: Longshot PC has it as a mod.
#include "menu_module.h"

#ifdef __PROSPERO__
#include <string>

namespace mkwvk {
namespace {
const char* tx_christmas(int v) {
    static const char* t[] = {"Off", "Christmas days", "Always"};
    return (unsigned)v < 3 ? t[v] : t[0];
}
const char* tx_falling(int v) {
    static const char* t[] = {"Off", "Light", "Changing", "Heavy"};
    return (unsigned)v < 4 ? t[v] : t[0];
}
MODULE_HINTS(hn_christmas, 0, nullptr, "On by itself on December 24 and 25, by the console's date.", "On from now until you switch it off.")
bool its_on() { return opts.christmas != 0; }
}  // namespace

MENU_MODULE(christmas) {
    menu::tab("gameplay")
        .row({.key = "christmas_event",
              .label = "Christmas event",
              .help = "Hyrule in winter: snow on the ground and in the air, strings of lights, decorated trees, snowmen and presents in the villages and fields. From Longshot's Christmas mod by omgitsgela.",
              .value = &opts.christmas,
              .lo = 0, .hi = 2,
              .preset_exempt = true,
              .text = [](int v) { return std::string(tx_christmas(v)); },
              .hint = hn_christmas}, menu::before("bug_report").order(400))
        .row({.key = "christmas_snow_on_the_ground",
              .label = "Snow on the ground",
              .help = "Snow lies on the ground, the roofs and the trees during the Christmas event, out of doors. The first time you visit a place it settles over some seconds, as the "
                      "console makes the shaders for it. They are kept.",
              .kind = menu::Kind::Toggle,
              .value = &opts.christmas_ground,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .shown = its_on}, menu::before("bug_report").order(401))
        .row({.key = "christmas_falling_snow",
              .label = "Falling snow",
              .help = "How much snow falls during the Christmas event, out of doors. Changing is the event's own weather: one to three storms in each day of 12 minutes, most of them light, and dry hours between.",
              .value = &opts.christmas_snow,
              .lo = 0, .hi = 3,
              .preset_exempt = true,
              .shown = its_on,
              .text = [](int v) { return std::string(tx_falling(v)); }}, menu::before("bug_report").order(402))
        .row({.key = "christmas_lights_and_props",
              .label = "Lights and decorations",
              .help = "The Christmas event's strings of lights, trees, snowmen, presents and wreaths.",
              .kind = menu::Kind::Toggle,
              .value = &opts.christmas_lights,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .shown = its_on}, menu::before("bug_report").order(403));
}
}  // namespace mkwvk
#endif
