/* A note of what is being tried, for steps that can take the whole program down with them.
 *
 * A graphics driver can crash inside a call that only asks whether it can do something, and there is nothing to
 * catch then. So the step is written to a small file before it starts and marked as passed after it. When the next
 * start finds a step still under way, the program ended in it, and how it ended decides: a crash counts, a program
 * that was closed or taken by the system does not. */
#ifndef ZOHAR_ZTRIAL_H
#define ZOHAR_ZTRIAL_H

#include <cstdint>
#include <string>

struct ZTrial;

enum { ZTRIAL_END_UNKNOWN = 0, ZTRIAL_END_CRASH, ZTRIAL_END_OTHER };

/* How the last run of the program ended, and when (seconds since 1970). */
struct ZTrialEnd {
    int how = ZTRIAL_END_UNKNOWN;
    int64_t when = 0;
};

/* What the system told this start of the last one: ZOHAR_LAST_END, "crash,SECONDS" or "other,SECONDS", which the
 * Android activity passes (ZoharActivity.getArguments). Unknown without it. */
ZTrialEnd ztrial_last_end();

/* Opens the notes in the file path, which need not be there. They belong to owner (one line, as the graphics
 * driver's name and version): those of another owner are forgotten. A step that was under way is settled by last: a
 * crash since it began counts, another end does not, and two ends that nobody knows anything of, with no pass of the
 * step between them, count as one crash. */
ZTrial *ztrial_open(const std::string &path, const std::string &owner, const ZTrialEnd &last);
void ztrial_close(ZTrial *t);

/* The crashes and failures in a row in this step. */
int ztrial_crashes(const ZTrial *t, const char *step);
/* Whether the step has passed, with the same version of what it tries. */
bool ztrial_has_passed(const ZTrial *t, const char *step, uint64_t version);
/* The step begins: the note is in the file when this returns. False when it cannot be written. */
bool ztrial_begin(ZTrial *t, const char *step);
/* The step is over and the program still there: its crashes are forgotten. */
void ztrial_passed(ZTrial *t, const char *step, uint64_t version);
/* The step is over and did not work. Once can have another cause, as too little memory just then: two in a row count
 * as a crash, like two ends that nobody can explain. */
void ztrial_failed(ZTrial *t, const char *step);

#endif
