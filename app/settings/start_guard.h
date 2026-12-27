/* Keeps a game that crashes while it starts from doing so for good. The graphics settings decide what the graphics
 * driver is asked for, and a driver that crashes on one of them ends the program at every start, before anybody could
 * change the setting in the game. After two crashes in a row while starting, the next start takes the defaults of the
 * graphics settings; when they are in force already, or did not help, it computes the models on the processor too
 * (video.vertex_stage). The file gets them once that start has gone well. Until then it keeps the player's, and when
 * nothing helps they come back: the crashes have another cause then. */
#ifndef ZOHAR_APP_START_GUARD_H
#define ZOHAR_APP_START_GUARD_H

#include "zohar/zcfg.h"
#include "zohar/ztrial.h"

#include <cstdint>
#include <string>

struct StartGuard;

/* A start begins. After the settings were read, before the command line's and before the window. file: its notes
 * (ztrial.h), last: how the last run ended, settings_path: where changed settings are written, empty for nowhere. */
StartGuard *start_guard_begin(ZcfgRegistry *settings, const std::string &settings_path, const std::string &file,
                              const ZTrialEnd &last, int log);
/* Whether this start takes other graphics settings than the player's. */
bool start_guard_changed(const StartGuard *g);
/* Once a turn while the game runs, with the present time less that spent outside the program: ten seconds in, the
 * start has gone well. */
void start_guard_turn(StartGuard *g, uint64_t now_ns);
/* The session ends in order, which is as good. Frees it. */
void start_guard_end(StartGuard *g);

#endif
