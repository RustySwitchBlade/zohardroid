/* What a game needed of the graphics driver at earlier starts, for drivers that cannot be given back what they compiled
 * (zr_vk_cache.cpp, no_file): everything is compiled at every start there, a fifth of a second for each state of a draw
 * on a slow phone. The file names the states that were drawn with, by their keys, and how soon after the start, so that a
 * start waits for those alone that it needs at once, and the answers of the tests that the device is put through.
 *
 * A text of lines. Those that cannot be read are left out. With other shaders or another driver (the identity) the answers
 * no longer count, and the states stay: which ones a game draws with depends on neither. Not for several threads at a
 * time. */
#ifndef ZR_STATE_STORE_H
#define ZR_STATE_STORE_H

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>

class ZrStateStore {
  public:
    static constexpr size_t kMostStates = 4096;

    /* Takes what the file holds. identity: one line. */
    void open(std::string path, std::string identity) {
        path_ = std::move(path);
        identity_ = std::move(identity);
        states_.clear();
        answers_.clear();
        dirty_ = false;
        std::FILE *file = std::fopen(path_.c_str(), "rb");
        if (!file)
            return;
        char line[512];
        bool ours = false;
        for (int number = 0; std::fgets(line, sizeof(line), file); number++) {
            std::string text = line;
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                text.pop_back();
            if (number == 0) {
                if (text != kHead)
                    break;
            } else if (number == 1) {
                ours = text == identity_;
                dirty_ = !ours;
            } else {
                uint64_t key = 0;
                unsigned seconds = 0;
                int value = 0, length = 0;
                if (std::sscanf(text.c_str(), "state %" SCNx64 " %u%n", &key, &seconds, &length) == 2 &&
                    length == static_cast<int>(text.size())) {
                    if (states_.size() < kMostStates)
                        states_[key] = seconds;
                } else if (ours && std::sscanf(text.c_str(), "answer %d %n", &value, &length) == 1 && length > 0 &&
                           static_cast<size_t>(length) < text.size()) {
                    answers_[text.substr(static_cast<size_t>(length))] = value;
                }
            }
        }
        std::fclose(file);
    }

    bool empty() const { return states_.empty(); }
    size_t size() const { return states_.size(); }

    /* How many seconds after its start a session first drew with a state, the soonest of all; false for one never used. */
    bool find(uint64_t key, unsigned *seconds) const {
        const auto at = states_.find(key);
        if (at == states_.end())
            return false;
        *seconds = at->second;
        return true;
    }

    /* Every state of the file, in the order of the keys. */
    std::map<uint64_t, unsigned> states() const { return {states_.begin(), states_.end()}; }

    void note(uint64_t key, unsigned seconds) {
        const auto [at, added] = states_.try_emplace(key, seconds);
        if (!added && at->second <= seconds)
            return;
        at->second = seconds;
        dirty_ = true;
    }

    bool answer(const std::string &question, int *value) const {
        const auto at = answers_.find(question);
        if (at == answers_.end())
            return false;
        *value = at->second;
        return true;
    }

    void set_answer(const std::string &question, int value) {
        const auto [at, added] = answers_.try_emplace(question, value);
        if (!added && at->second == value)
            return;
        at->second = value;
        dirty_ = true;
    }

    bool dirty() const { return dirty_; }

    /* The whole file as text, for writing it elsewhere than on the thread that draws. */
    std::string text() {
        std::string out = std::string(kHead) + "\n" + identity_ + "\n";
        char line[64];
        for (const auto &[question, value] : answers_) {
            std::snprintf(line, sizeof(line), "answer %d ", value);
            out += line + question + "\n";
        }
        for (const auto &[key, seconds] : states_) {
            std::snprintf(line, sizeof(line), "state %016" PRIx64 " %u\n", key, seconds);
            out += line;
        }
        dirty_ = false;
        return out;
    }

    const std::string &path() const { return path_; }

    /* First to another file, which then takes its place: a program that ends meanwhile leaves the old one. */
    static bool write(const std::string &path, const std::string &text) {
        const std::string next = path + ".new";
        std::FILE *file = std::fopen(next.c_str(), "wb");
        if (!file)
            return false;
        const bool whole = std::fwrite(text.data(), 1, text.size(), file) == text.size();
        if ((std::fclose(file) == 0) && whole && std::rename(next.c_str(), path.c_str()) == 0)
            return true;
        std::remove(next.c_str());
        return false;
    }

  private:
    static constexpr const char *kHead = "zohar states 1";
    std::string path_, identity_;
    std::unordered_map<uint64_t, unsigned> states_;
    std::map<std::string, int> answers_;
    bool dirty_ = false;
};

#endif
