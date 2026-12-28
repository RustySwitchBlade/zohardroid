/* The file of the draw states that a game used and of the answers of the device's tests (zr_state_store.h). */
#include "zr_state_store.h"
#include "ztest.h"

#include <cstdio>
#include <string>

namespace {

void states(const std::string &folder) {
    const std::string path = folder + "/test_states.txt", who = "Chip X driver 1.2 0123 40";
    std::remove(path.c_str());
    ZrStateStore store;
    store.open(path, who);
    unsigned seconds = 0;
    int value = 0;
    ZTEST_CHECK(store.empty() && !store.dirty());
    store.note(0xFEDCBA9876543210ull, 12);
    store.note(5, 90);
    store.note(5, 95); /* later than known: nothing new */
    store.set_answer("second layers", -1);
    store.set_answer("outputs 127", 1);
    ZTEST_CHECK(store.dirty());
    ZTEST_CHECK(ZrStateStore::write(path, store.text()));
    ZTEST_CHECK(!store.dirty());
    store.note(5, 200);
    ZTEST_CHECK(!store.dirty());

    ZrStateStore again;
    again.open(path, who);
    ZTEST_CHECK_EQ(again.size(), 2u);
    ZTEST_CHECK(again.find(0xFEDCBA9876543210ull, &seconds) && seconds == 12);
    ZTEST_CHECK(again.find(5, &seconds) && seconds == 90);
    ZTEST_CHECK(!again.find(6, &seconds));
    ZTEST_CHECK(again.answer("second layers", &value) && value == -1);
    ZTEST_CHECK(again.answer("outputs 127", &value) && value == 1);
    ZTEST_CHECK(!again.answer("outputs", &value));
    again.note(5, 3);
    ZTEST_CHECK(again.dirty());

    /* Another driver or other shaders: the states stay, the answers do not, and the file is written anew. */
    again.open(path, "Chip X driver 1.3 0123 40");
    int other = 0;
    ZTEST_CHECK(again.size() == 2 && !again.answer("second layers", &other) && again.dirty());

    /* Damaged lines are left out, the others stay. */
    std::FILE *file = std::fopen(path.c_str(), "wb");
    std::fprintf(file, "zohar states 1\r\n%s\r\nstate 000000000000000a 4\r\nstate zz 4\nstate 0b\nstate 0c 5 6\nanswer x y\n"
                       "answer 7 \nanswer 3 a b\n\nstate 000000000000000d 7", who.c_str());
    std::fclose(file);
    again.open(path, who);
    ZTEST_CHECK_EQ(again.size(), 2u);
    ZTEST_CHECK(again.find(10, &seconds) && seconds == 4);
    ZTEST_CHECK(again.find(13, &seconds) && seconds == 7);
    ZTEST_CHECK(again.answer("a b", &value) && value == 3);
    file = std::fopen(path.c_str(), "wb");
    std::fputs("something else\n", file);
    std::fclose(file);
    again.open(path, who);
    ZTEST_CHECK(again.empty());
    std::remove(path.c_str());
    ZTEST_CHECK(!ZrStateStore::write(folder + "/no such folder/x", "text"));
}

} // namespace

int main(int argc, char **argv) {
    states(argc > 1 ? argv[1] : ".");
    ZTEST_END();
}
