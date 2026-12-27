/* Rewrites a shader so that a pixel is dropped in one place, at the end of the fragment stage.
 *
 * PowerVR's driver for the Rogue chips makes a program that never ends of a fragment stage that discards inside the
 * functions it calls: the graphics chip stands still, and the whole phone with it, until the system gives up on it
 * (seen on a GE8300 with driver 1.11, Umidigi A3S, with the alpha test of the draw program). So the functions only note
 * that the pixel goes, and the stage drops it before it returns:
 *
 *     @fragment fn fs(in: V) -> @location(0) vec4f { ... discard; ... }
 *
 * becomes a function fs_kept with "dropped = true;" in place of each discard, and
 *
 *     @fragment fn fs(in: V) -> @location(0) vec4f {
 *         let kept = fs_kept(in);
 *         if (dropped) { discard; }
 *         return kept;
 *     }
 *
 * A discard in the body of the stage itself also ends the stage there ("dropped = true; return Result();"), so that the
 * effects still leave early.
 *
 * The picture is the same: a discarded pixel goes on running as a helper of its neighbours anyway, and the only write to
 * memory from a fragment stage, the note of the touched tiles in shadow.wgsl, changes nothing for a pixel that is
 * dropped: its tile stays as empty as one without the note. A new write in a stage that drops pixels has to ask dropped
 * first. */
#ifndef ZR_WGSL_DROP_H
#define ZR_WGSL_DROP_H

#include <string>

namespace zr_wgsl_drop {

/* The rewritten source. Only stages that can reach a discard change, so that the depth test may still run before the
 * others. guard: a condition that must hold too, as the name of an override that is off where nothing is dropped, or
 * empty; it is used only when the source declares it. A source without a discard comes back as it is, and so does one
 * that this cannot read, with problem set to what it was. */
std::string at_end(const std::string &source, const std::string &guard, std::string *problem);

} // namespace zr_wgsl_drop

#endif
