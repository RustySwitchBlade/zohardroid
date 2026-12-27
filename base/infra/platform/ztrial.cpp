#include "zohar/ztrial.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#ifdef __ANDROID__
#include <unistd.h>
#endif

namespace {

enum { STATE_IDLE = 0, STATE_UNDER_WAY, STATE_PASSED };

struct Step {
    std::string name;
    int state = STATE_IDLE;
    int crashes = 0, doubts = 0; /* doubts: unexplained ends and failures since the last crash or pass, at most 1 */
    uint64_t version = 0;
    int64_t began = 0;
};

const char kHead[] = "zohar trials 1\n";
/* The two clocks are the same one, but one of the times is rounded. */
constexpr int64_t kSlack = 2;

} // namespace

struct ZTrial {
    std::string path, owner;
    std::vector<Step> steps;
};

namespace {

const Step *find(const ZTrial *t, const char *name) {
    if (t)
        for (const Step &s : t->steps)
            if (s.name == name)
                return &s;
    return nullptr;
}

Step &make(ZTrial *t, const char *name) {
    if (const Step *s = find(t, name))
        return const_cast<Step &>(*s);
    t->steps.emplace_back();
    t->steps.back().name = name;
    return t->steps.back();
}

bool write(const ZTrial *t) {
    std::FILE *f = std::fopen(t->path.c_str(), "wb");
    if (!f)
        return false;
    bool ok = std::fprintf(f, "%s%s\n", kHead, t->owner.c_str()) > 0;
    bool under_way = false;
    for (const Step &s : t->steps) {
        under_way = under_way || s.state == STATE_UNDER_WAY;
        ok = std::fprintf(f, "%s %d %d %d %016" PRIx64 " %" PRId64 "\n", s.name.c_str(), s.state, s.crashes, s.doubts,
                          s.version, s.began) > 0 &&
             ok;
    }
    ok = std::fflush(f) == 0 && ok;
#ifdef __ANDROID__
    /* A driver can take the phone down too, not only the program. Not after the step: that is in the middle of play. */
    if (under_way)
        ok = fsync(fileno(f)) == 0 && ok;
#else
    (void)under_way;
#endif
    return std::fclose(f) == 0 && ok;
}

/* The steps of the file when it belongs to the owner, none otherwise. A line that was cut short is left out. */
void read(ZTrial *t) {
    std::FILE *f = std::fopen(t->path.c_str(), "rb");
    if (!f)
        return;
    char line[1024];
    const bool ours = std::fgets(line, sizeof(line), f) && !std::strcmp(line, kHead) &&
                      std::fgets(line, sizeof(line), f) && t->owner + "\n" == line;
    while (ours && std::fgets(line, sizeof(line), f)) {
        char name[32];
        Step s;
        if (!std::strchr(line, '\n') ||
            std::sscanf(line, "%31s %d %d %d %" SCNx64 " %" SCNd64, name, &s.state, &s.crashes, &s.doubts, &s.version,
                        &s.began) != 6 ||
            s.state < STATE_IDLE || s.state > STATE_PASSED || s.crashes < 0 || s.doubts < 0)
            continue;
        s.name = name;
        t->steps.push_back(s);
    }
    std::fclose(f);
}

void crashed(Step &s) {
    s.crashes++;
    s.doubts = 0;
}

void doubt(Step &s) {
    if (s.doubts > 0)
        crashed(s);
    else
        s.doubts++;
}

void settle(Step &s, const ZTrialEnd &last) {
    s.state = STATE_IDLE;
    const bool since = last.when + kSlack >= s.began; /* else it is the end of a run before that one */
    if (since && last.how == ZTRIAL_END_OTHER)
        return;
    if (since && last.how == ZTRIAL_END_CRASH)
        crashed(s);
    else
        doubt(s);
}

} // namespace

ZTrialEnd ztrial_last_end() {
    ZTrialEnd end;
    const char *text = std::getenv("ZOHAR_LAST_END");
    const char *comma = text ? std::strchr(text, ',') : nullptr;
    if (!comma)
        return end;
    const std::string how(text, comma);
    end.how = how == "crash" ? ZTRIAL_END_CRASH : how == "other" ? ZTRIAL_END_OTHER : ZTRIAL_END_UNKNOWN;
    end.when = std::strtoll(comma + 1, nullptr, 10);
    return end;
}

ZTrial *ztrial_open(const std::string &path, const std::string &owner, const ZTrialEnd &last) {
    ZTrial *t = new ZTrial();
    t->path = path;
    for (const char c : owner)
        t->owner += c == '\n' || c == '\r' ? ' ' : c;
    if (t->owner.size() > 900) /* a line that read takes whole */
        t->owner.resize(900);
    read(t);
    bool settled = false;
    for (Step &s : t->steps) {
        if (s.state != STATE_UNDER_WAY)
            continue;
        settle(s, last);
        settled = true;
    }
    if (settled)
        write(t);
    return t;
}

void ztrial_close(ZTrial *t) {
    delete t;
}

int ztrial_crashes(const ZTrial *t, const char *step) {
    const Step *s = find(t, step);
    return s ? s->crashes : 0;
}

bool ztrial_has_passed(const ZTrial *t, const char *step, uint64_t version) {
    const Step *s = find(t, step);
    return s && s->state == STATE_PASSED && s->version == version;
}

bool ztrial_begin(ZTrial *t, const char *step) {
    if (!t)
        return false;
    Step &s = make(t, step);
    s.state = STATE_UNDER_WAY;
    s.began = static_cast<int64_t>(std::time(nullptr));
    return write(t);
}

void ztrial_passed(ZTrial *t, const char *step, uint64_t version) {
    if (!t)
        return;
    Step &s = make(t, step);
    s.state = STATE_PASSED;
    s.crashes = s.doubts = 0;
    s.version = version;
    write(t);
}

void ztrial_failed(ZTrial *t, const char *step) {
    if (!t)
        return;
    Step &s = make(t, step);
    s.state = STATE_IDLE;
    doubt(s);
    write(t);
}
