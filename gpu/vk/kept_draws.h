// The draws never left out of a frame (vk_draw.cpp may_be_left_out; Longshot Trinity v1.3.1). A draw whose pipeline is still being made is left out where
// its targets hold an earlier frame's picture: mostly a plant or a rock a frame late. Two kinds are seen when they are missing, and get theirs at once,
// from the driver's cache, at about a millisecond each:
//  - a character's. The game draws one in layers, a mesh a material: with the layer that has Link's colour left out and the one over it drawn, he is
//    white for as long as that takes (reported on v1.0.0, as he went into the water in Kokiri Forest: his wet look's pipelines, let go of since). And no texture
//    of his is put off to a later frame, a flat one drawn in its place;
//  - one over the whole picture (the light, the fog, the last pass): the screen flashes.
// Both rules are Longshot Oberon's (rimidalv333, GPL-3.0, github.com/rimidalv333/longshot-oberon: its CD_PIPE, CD1 and FS_WAIT2, 3.1.0 to 3.2.0).
// RX_VK_KEEP_DRAWS: 3 both, 1 the characters', 2 those over the picture, 0 neither. No GPU, no game: tests/test_kept_draws.py
#pragma once

#include <cstdint>

namespace mkwvk::kept_draws {

enum : int { kCharacters = 1, kPicture = 2 };
/// A uniform buffer that can be a palette of bones: whole matrices of 3 by 4 floats
inline bool bones(uint64_t addr, uint64_t size) { return addr && size >= 48 && size % 48 == 0; }
/// A mesh with bones: at the vertex stage's buffer 3, or at 4 behind the scene's own with a joint at attribute 6 (at 4 alone: another draw's, left there)
inline bool character(bool mesh, bool indexed, int attributes, bool bones_at_3, bool bones_at_4, bool joint_at_6) {
    return !mesh && indexed && attributes >= 4 && (bones_at_3 || (bones_at_4 && joint_at_6 && attributes >= 7));
}
/// A triangle, a quad or two triangles into a target as big as a picture
inline bool picture(bool mesh, bool indirect, int64_t count, int colours, uint32_t width, uint32_t height) {
    return !mesh && !indirect && count > 0 && count <= 6 && colours >= 1 && width >= 640 && height >= 360;
}

} // namespace mkwvk::kept_draws
