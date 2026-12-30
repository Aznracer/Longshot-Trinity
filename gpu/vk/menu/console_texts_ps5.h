// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Aznracer and the Longshot Trinity contributors (NOTICE)
// (Longshot Trinity v1.5.0) What some rows say on the console, where the row's own words are a PC's (a player's report, December 28, 2026), and the rows that do nothing there. By key,
// a page's or an action's by its name after an @: the tables stay as the other platforms have them (vk_menu.cpp, where the rows are put together, and row_shown).
#pragma once

#include <cstring>

namespace console_texts {
/// The row's help on the console; nullptr: the module's own
inline const char* help(const char* key) {
    static constexpr struct {
        const char *key, *help;
    } t[] = {
        {"quality_preset", "Sets the Output resolution, the Upscaler, the scaling and detail rows and the frame rate cap for a PS5. The first one is what Longshot Trinity comes with. "
                           "The two for a PS5 Pro set Frame generation too. A new Output resolution applies at the next start."},
        {"ultrawide", "The picture's shape: your TV's own, the game's 16:9, or another. The Output resolution lists that shape's sizes. Applies after a restart."},
        {"output_res", "The size the game draws its whole picture at, before it is scaled to the TV's. Higher is sharper, and takes more memory and GPU time. Applies after a restart."},
        {"@Custom output size", "An Output resolution of your own, as width x height, such as 2816x1584. Each side is rounded down to a multiple of 8. Empty: none. Applies after a restart."},
        {"dynamic_resolution", "Draws the 3D smaller while the GPU can't keep up, and larger again once it can."},
        {"sharpness", "Sharpens the finished picture, with any scaling filter. Too much shows halos around edges."},
        {"frame_generation", "Makes frames between the game's own, for smoother motion, at a little input delay. Auto makes one for each time a 120 Hz TV refreshes. Fast motion or camera "
                             "cuts can show artifacts."},
        {"frame_rate_cap", "Limits the frames the game draws; generated frames come on top. Changes at once. Past 60 is experimental: the game keeps real time, but some cutscenes and bosses "
                           "can misbehave (Gohma, the intro's narration). 60 is the safe choice."},
        {"upscaling", "How the finished picture is scaled to the TV's size, when the Output resolution is another."},
        {"hdr", "HDR10 on an HDR TV. Expanded: the game's SDR picture, its white at the paper white and its highlights up to the peak. Native: the game's own HDR, told the TV's peak and "
                "paper white."},
        {"volume", "How loud the game plays. The game's own sound settings still apply."},
        {"menu_theme", "How this menu looks: Trinity, black and red; Modern dark; or Classic, the game's own tan and gold."},
        {"restart", "Closes the game and starts it again. Save your progress first. Press the confirm button twice to restart. If it does not come back by itself, start it from the home "
                    "screen: your settings are saved."},
        {"quit", "Save your progress first. Press the confirm button twice to quit."},
        {"disable_camera_centering", "Stops the camera gradually turning toward the direction you move. Off keeps the game's standard behavior. Manual camera controls and recentering still "
                                     "work."},
        {"camera_speed", "How fast the right stick turns the camera, in percent of the game's own speed. The game's own camera speed setting still applies."},
        {"vibration", "How the controller vibrates. Auto plays the game's HD rumble on the DualSense's voice coils (over Remote Play, as plain vibration, unless the row below says so). Basic is plain "
                      "vibration. Off stops it."},
        {"@Controller speaker", "Which sounds play from the DualSense's own speaker: Navi, pick-ups, the ocarina, items, swords and more, each off or on. Headphones in the controller take them too."},
        {"pad_speaker_volume", "How loud the controller's speaker plays, over the console's own volume for it. A short tone plays on it when you change this."},
        {"pad_speaker_sync", "Lines up the sounds set to On + TV. If the controller plays later than the TV, go below 0: the TV waits. If the TV plays later, go above 0: the controller waits."},
        {"motion_controls", "Aims and looks with the DualSense's gyroscope where the game uses motion, as on the Switch."},
        {"sprint", "With Sprint On, click the left stick while moving: Link runs without rolling, talking or picking things up, and moves as before once you click it again. The Controls "
                   "page changes the button, and its Sprint Toggle cell whether you hold it."},
    };
    for (const auto& r : t)
        if (key && !std::strcmp(r.key, key)) return r.help;
    if (key && !std::strncmp(key, "pad_speaker_", 12) && std::strcmp(key, "pad_speaker_sync"))
        return "Off: this sound plays on the TV, with the rest of the game. On: from the controller, and no longer on the TV. On + TV: from both.";
    return nullptr;
}
/// A row for what only a PC has: a window, a mouse, a keyboard, more than one graphics card or screen, RenHDrum's and the USB sound card's ways to a DualSense
inline bool hidden(const char* key) {
    static constexpr const char* t[] = {"fullscreen", "fullscreen_monitor", "gpu_device", "mute_in_background", "output_device", "pad_speaker_headphones", "pad_speaker_headphone_volume", "controller_in_background",
                                        "mouse_camera", "mouse_sensitivity", "invert_mouse_vertical", "invert_mouse_horizontal", "dualsense_hd_haptics", "walk_mode", "walk_speed",
                                        "menu_shortcut", "compact_menu_key", "scan_tag"};
    for (const char* k : t)
        if (key && !std::strcmp(k, key)) return true;
    return false;
}
} // namespace console_texts
