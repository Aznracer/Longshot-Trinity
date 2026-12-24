// The Insert menu's Debug tab's own rows (#1633): the Debug tools' switch (turning it on asks first: vk_menu.cpp set_row's
// debug warning), Autosave (works with the tools off) and Damage taken (with the tools on: row_shown). The tools themselves,
// the panel's rows drawn and pressed by the ImGui menu's own code (cheat_press, draw_debug_rows), stay vk_menu.cpp's custom
// section until the panels' rework.
#include "menu_module.h"

#include <string>

namespace mkwvk {

namespace {
const char* tx_damage_taken(int v) {
    static const char* const names[] = {"Half", "Normal", "Double", "Quadruple"};
    return names[v >= 0 && v < 4 ? v : 1];
}
} // namespace

MENU_MODULE(debug_tools) {
    menu::tab("debug")
        .row({.key = "debug_tools",
              .label = "Debug tools",
              .help = "Testing tools: no-clip flight, a free camera, teleport, Link's age, the inventory, the clock, heart protection and "
                      "movement speed. Off puts flight, the free camera and heart protection away and Link back to his own speed and damage.",
              .kind = menu::Kind::Toggle,
              .value = &opts.debug_tools,
              .lo = 0, .hi = 1,
              .preset_exempt = true}, menu::first())
        .row({.key = "autosave:",
              .label = "Autosave:",
              .help = "Works with Debug tools off. Turning it off skips supported autosaves. You can still save manually.",
              .kind = menu::Kind::Toggle,
              .value = &opts.transition_autosave,
              .lo = 0, .hi = 1,
              .preset_exempt = true}, menu::after("@Heart protection").order(10))   // (where the table had it: the tools' panel lays them out)
        .row({.key = "damage_taken",
              .label = "Damage taken",
              .help = "How much health Link loses from a hit. Normal is unchanged. Half rounds up to the next quarter heart. "
                      "Changes apply at once; healing is unchanged. Heart protection takes priority. Debug tools Off makes it Normal "
                      "until they are on again.",
              .value = &opts.damage_taken,
              .lo = 0, .hi = 3,
              .preset_exempt = true,
              .text = [](int v) { return std::string(tx_damage_taken(v)); }}, menu::after("@Heart protection").order(20))
        // (Longshot #3255, by way of Grapnel Shot) the game's own invincibility: no hit lands, no knockback; for the run, never saved
        .row({.key = "invincible",
              .label = "Invincible",
              .help = "Hits pass Link by: no damage and no knockback, through the game's own invincibility. A hit the game makes "
                      "land anyway still does. For this run only. Debug tools Off turns it off.",
              .kind = menu::Kind::Toggle,
              .value = &opts.invincible,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .unsaved = true}, menu::after("@Heart protection").order(25))
        // (Longshot Trinity) the magic meter kept full, through the game's own magic value; for the run, never saved
        .row({.key = "infinite_magic",
              .label = "Infinite magic",
              .help = "Keeps the magic meter full once Link has it. For this run only. Debug tools Off turns it off.",
              .kind = menu::Kind::Toggle,
              .value = &opts.infinite_magic,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .unsaved = true}, menu::after("@Heart protection").order(26))
        .row({.key = "infinite_items",
              .label = "Infinite items",
              .help = "Deku Sticks, Deku Nuts, Bombs, Bombchus, Deku Seeds, Arrows and Magic Beans never go down: one used comes "
                      "straight back. For this run only. Debug tools Off turns it off.",
              .kind = menu::Kind::Toggle,
              .value = &opts.infinite_items,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .unsaved = true}, menu::after("@Heart protection").order(27))
        .row({.key = "infinite_rupees",
              .label = "Infinite rupees",
              .help = "Keeps your wallet full. The rupees stay when you turn it off, and are saved with your game. For this run only. "
                      "Debug tools Off turns it off.",
              .kind = menu::Kind::Toggle,
              .value = &opts.infinite_rupees,
              .lo = 0, .hi = 1,
              .preset_exempt = true,
              .unsaved = true}, menu::after("@Heart protection").order(28));
}

} // namespace mkwvk
