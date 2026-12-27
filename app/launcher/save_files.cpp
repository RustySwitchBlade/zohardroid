#include "save_files.h"

#include "scratch_file.h"
#include "small_zip.h"
#include "ui_strings.h"

#include "zohar/zp.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <memory>
#include <vector>

namespace {

/* The date and time of a save in the computer's own time zone: the card's times run in the console's. A card can
 * hold a date beyond what the system's calendar has: it is left out. */
std::string time_text(uint64_t write_time) {
    const std::time_t seconds = static_cast<std::time_t>(write_time);
    std::tm local = {};
#ifdef _WIN32
    if (localtime_s(&local, &seconds) != 0)
        return "—";
#else
    if (!localtime_r(&seconds, &local))
        return "—";
#endif
    char when[32];
    std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &local);
    return when;
}

std::string state_text(const ZsvSlotInfo &info) {
    switch (info.state) {
    case ZSV_SLOT_CORRUPT: return ui_text("launcher.saves.state_damaged");
    case ZSV_SLOT_OTHER_DATA_SET: return ui_text("launcher.saves.state_other");
    default:
        return info.from_backup ? ui_format("launcher.saves.backup", {time_text(info.write_time)})
                                : time_text(info.write_time);
    }
}

ZsvStore *open_store(const ZsvTransfer *t, const std::string &program) {
    return t->store_open(program.empty() ? nullptr : program.c_str());
}

bool ends_with(const std::string &text, const char *tail) {
    const size_t n = std::strlen(tail);
    return text.size() >= n && text.compare(text.size() - n, n, tail) == 0;
}

/* The name with the extension. The system's dialog asked about the name as it was typed, so a file that has the
 * longer name is kept and a number is added. */
std::string free_name(const std::string &name, const char *extension) {
    std::string path = name + extension;
    std::error_code ec;
    for (int n = 2; std::filesystem::exists(std::filesystem::path(std::u8string(path.begin(), path.end())), ec); n++)
        path = name + " (" + std::to_string(n) + ")" + extension;
    return path;
}

bool card_name(const std::string &lower) {
    return ends_with(lower, ".ps2") || ends_with(lower, ".mcd") || ends_with(lower, ".mc2") || ends_with(lower, ".bin");
}

std::string lower_case(std::string text) {
    for (char &c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

/* The file that an export writes. Its name decides between a card image and a .psu file, else card does, the kind
 * the player chose. A name without the extension of its kind gets it, except that of a file that is there: a card
 * image may be named anything. */
std::string export_target(const std::string &name, bool card, bool *image) {
    const std::string lower = lower_case(name);
    const bool psu_name = ends_with(lower, ".psu");
    *image = true;
    if (card_name(lower))
        return name;
    *image = card;
    if (!card)
        return psu_name ? name : free_name(name, ".psu");
    if (psu_name)
        return free_name(name.substr(0, name.size() - 4), ".ps2");
    std::error_code ec;
    const bool there = std::filesystem::exists(path_of_utf8(name), ec);
    return there ? name : free_name(name, ".ps2");
}

/* The largest file that is taken in: a card of 128 MB with its check bytes. */
const size_t kLargestFile = size_t{140} << 20;
/* Of a .zip, at most this many files are looked at. */
const size_t kMostPacked = 500;
const size_t kLargestPacked = size_t{512} << 20; /* all of them together, unpacked */

/* Writes a new file at a path, by way of one beside it, so that a failure leaves what was there. */
bool put_file(const std::string &path, const std::vector<uint8_t> &bytes) {
    const std::string temp = path + ".tmp";
    std::error_code ec;
    if (write_whole(std::fopen(temp.c_str(), "wb"), bytes))
        std::filesystem::rename(path_of_utf8(temp), path_of_utf8(path), ec);
    else
        ec = std::make_error_code(std::errc::io_error);
    if (!ec)
        return true;
    std::filesystem::remove(path_of_utf8(temp), ec);
    return false;
}

/* A document that could not be written and has lost what was in it: beside the errors of the base, which are negative.
 */
const int kTargetLost = 1;

/* The chosen document of an export. The system's chooser has made it, empty, unless the player chose one that was
 * there: an empty one goes away again when the export fails, and the old content of the other comes back. */
class Document {
  public:
    explicit Document(const std::string &address) : address_(address) {
        readable = read_chosen(address, kLargestFile, &before) == Z_OK;
        /* A service that fails can look like the end of an empty file. */
        if (before.empty() && zp_document_size(address.c_str()) > 0)
            readable = false;
        empty_ = readable && before.empty();
    }
    ~Document() {
        if (empty_)
            zp_remove_document(address_.c_str());
    }
    Document(const Document &) = delete;
    Document &operator=(const Document &) = delete;
    /* Z_OK, Z_ERROR_IO with the document as it was, or kTargetLost. */
    int put(const std::vector<uint8_t> &bytes) {
        const ScratchFile fresh(".tmp"), old(".tmp");
        /* Both files are there before the document is touched. */
        if (!fresh.fill(bytes) || (!before.empty() && !old.fill(before)))
            return Z_ERROR_IO;
        if (zp_copy_to_document(fresh.path.c_str(), address_.c_str())) {
            empty_ = false;
            return Z_OK;
        }
        /* What is in it now decides: one that could not even be opened for writing is as it was. */
        const auto as_before = [this]() {
            std::vector<uint8_t> now;
            return readable && read_chosen(address_, kLargestFile, &now) == Z_OK && now == before;
        };
        if (empty_ || as_before())
            return Z_ERROR_IO;
        if (!before.empty())
            zp_copy_to_document(old.path.c_str(), address_.c_str());
        return as_before() ? static_cast<int>(Z_ERROR_IO) : kTargetLost;
    }
    std::vector<uint8_t> before; /* what is in it */
    bool readable = false;

  private:
    std::string address_;
    bool empty_ = false;
};

std::string shown_name(const std::string &target) {
    return zp_is_document(target.c_str()) ? zp_document_name(target.c_str()) : target;
}

/* Writes the bytes to a chosen path or document: Z_OK, Z_ERROR_IO or kTargetLost. */
int put(const std::string &target, const std::vector<uint8_t> &bytes) {
    if (!zp_is_document(target.c_str()))
        return put_file(target, bytes) ? Z_OK : Z_ERROR_IO;
    return Document(target).put(bytes);
}

/* An export that ends before it writes: the document that the chooser made for it goes away again. */
void give_up(const std::string &target) {
    if (zp_is_document(target.c_str()))
        const Document none(target);
}

/* The bytes of the slot file that a read of the slot reads. Z_OK or the error of zsv_slot_file. */
int slot_file_bytes(ZsvStore *store, int slot, std::vector<uint8_t> *out) {
    char path[2048];
    const int result = zsv_slot_file(store, slot, path, sizeof(path));
    if (result != Z_OK)
        return result;
    return read_whole(std::fopen(path, "rb"), kLargestFile, out) ? Z_OK : Z_ERROR_IO;
}

/* What an import did, over all the files of its source. */
struct Tally {
    int found = 0, imported = 0;
    int in_use = 0;    /* the slot has a save */
    int damaged = 0;   /* or no save of the game's */
    int other = 0;     /* of another release */
    int unnamed = 0;   /* a .zsav whose name does not tell the slot */
    int unwritten = 0; /* the slot could not be written */
    int held = 0;      /* the automatic save, while the game runs */
    bool checksum = false;
};

void count(Tally *tally, int result) {
    int &where = result == Z_OK                  ? tally->imported
                 : result == Z_ERROR_BUSY        ? tally->in_use
                 : result == Z_ERROR_UNSUPPORTED ? tally->other
                 : result == Z_ERROR_IO          ? tally->unwritten
                                                 : tally->damaged;
    where++;
}

struct Import {
    const ZsvTransfer *t;
    ZsvStore *store;
    bool replace, game_runs;
    Tally tally;
    /* The slots that this import has written, by their numbers; the last one is the automatic save's. Each is taken
     * once, the first file of it in a .zip: a second write would push the player's own save out of the backup. */
    uint8_t taken[ZSV_TRANSFER_MAX_SLOTS + 1] = {};
};

const int kNoSlot = -2;

/* The slot of a .zsav by its name: autosave.zsav, slot003.zsav, also with something after it ("slot003 (1).zsav"). */
int slot_of_name(const ZsvTransfer *t, const std::string &name) {
    const std::string lower = lower_case(name.substr(name.find_last_of("/\\") + 1));
    if (lower.rfind("autosave", 0) == 0)
        return ZSV_SLOT_AUTOSAVE;
    if (lower.rfind("slot", 0) != 0)
        return kNoSlot;
    size_t end = 4;
    int slot = 0;
    for (; end < lower.size() && end < 8 && lower[end] >= '0' && lower[end] <= '9'; end++)
        slot = slot * 10 + (lower[end] - '0');
    return end == 7 && slot >= t->slot_first && slot < t->slot_first + t->slot_count ? slot : kNoSlot;
}

/* One slot file, bytes at path. */
void import_slot_file(Import *in, const std::string &path, const std::vector<uint8_t> &bytes, const std::string &name) {
    const int slot = slot_of_name(in->t, name);
    uint8_t *const taken = slot == kNoSlot             ? nullptr
                           : slot == ZSV_SLOT_AUTOSAVE ? &in->taken[ZSV_TRANSFER_MAX_SLOTS]
                                                       : &in->taken[slot];
    if (taken && *taken)
        return;
    in->tally.found++;
    if (slot == kNoSlot) {
        in->tally.unnamed++;
        return;
    }
    if (slot == ZSV_SLOT_AUTOSAVE && in->game_runs) {
        in->tally.held++;
        return;
    }
    /* The block passes the same check as one from a card, whoever made the file. */
    uint32_t size = 0;
    std::vector<uint8_t> block;
    int result = zsv_file_read(in->store, path.c_str(), nullptr, 0, &size);
    if (result == Z_ERROR_RANGE) {
        block.resize(size);
        result = zsv_file_read(in->store, path.c_str(), block.data(), size, &size);
    }
    if (result == Z_OK)
        result = in->t->block_check(block.data(), block.size());
    if (result == Z_OK) {
        ZsvSlotInfo there = {};
        std::vector<uint8_t> mine;
        zsv_slot_info(in->store, slot, &there);
        if (there.state != ZSV_SLOT_ABSENT && !in->replace)
            result = Z_ERROR_BUSY; /* also a damaged one, and one of another release: the player may want it */
        else if (there.state == ZSV_SLOT_VALID && slot_file_bytes(in->store, slot, &mine) == Z_OK && mine == bytes)
            result = Z_OK; /* it is there already: written once more it would only push the backup out */
        else
            result = zsv_slot_take_file(in->store, slot, path.c_str());
    }
    if (result == Z_OK || result == Z_ERROR_BUSY)
        *taken = 1;
    count(&in->tally, result);
}

/* A card or a save file. Returns whether it could be read, else why holds the reader's words. */
bool import_card(Import *in, const std::string &path, std::string *why) {
    const std::unique_ptr<ZsvTransferReport> report(new ZsvTransferReport());
    if (zsv_transfer_import_part(in->t, in->store, path.c_str(), in->replace ? 1 : 0, in->taken, report.get()) !=
        Z_OK) {
        *why = report->message;
        return false;
    }
    in->tally.found += report->entry_count;
    for (int i = 0; i < report->entry_count; i++)
        count(&in->tally, report->entries[i].result);
    in->tally.checksum = in->tally.checksum || report->checksum < 0;
    return true;
}

bool is_slot_file(const std::vector<uint8_t> &head) {
    return head.size() >= 4 && std::memcmp(head.data(), "ZSV1", 4) == 0;
}

/* The saves in a .zip: one of save_files_back_up, one of the saves folder, or one with cards and save files as people
 * pass them on. Other files in it are passed over. A name in it only tells what the file is, never a place to write. */
bool import_packed(Import *in, const std::vector<uint8_t> &bytes) {
    const auto file_of = [](const std::string &name) { return lower_case(name.substr(name.find_last_of("/\\") + 1)); };
    const auto wanted = [&](const std::string &name) {
        const std::string file = file_of(name);
        return !file.empty() && file[0] != '.' &&
               (ends_with(file, ".zsav") || card_name(file) || ends_with(file, ".psu") || ends_with(file, ".max"));
    };
    const auto visit = [&](const std::string &name, const std::vector<uint8_t> *content) {
        const ScratchFile copy(".tmp");
        std::string why;
        if (content && !copy.fill(*content)) {
            /* No room for the copy: the packed file itself is good. */
            in->tally.found++;
            in->tally.unwritten++;
        } else if (content && is_slot_file(*content)) {
            import_slot_file(in, copy.path, *content, file_of(name));
        } else if (!content || !import_card(in, copy.path, &why)) {
            in->tally.found++;
            in->tally.damaged++;
        }
    };
    return small_zip_read(bytes, kLargestFile, kLargestPacked, kMostPacked, wanted, visit);
}

const char *export_error(int result) {
    return result == kTargetLost         ? ui_text("launcher.saves.target_lost")
           : result == Z_ERROR_NOT_FOUND ? ui_text("launcher.saves.no_icons")
           : result == Z_ERROR_RANGE     ? ui_text("launcher.saves.card_full")
           : result == Z_ERROR_FORMAT    ? ui_text("launcher.saves.not_a_card")
           : result == Z_ERROR_CORRUPT   ? ui_text("launcher.saves.damaged")
                                         : ui_text("launcher.saves.not_written");
}

} // namespace

bool save_files_list(const ZsvTransfer *t, const std::string &program, std::vector<SaveFilesSlot> *out) {
    out->clear();
    ZsvStore *store = open_store(t, program);
    if (!store)
        return false;
    ZsvSlotInfo info = {};
    if (zsv_slot_info(store, ZSV_SLOT_AUTOSAVE, &info) == Z_OK && info.state != ZSV_SLOT_ABSENT)
        out->push_back({ZSV_SLOT_AUTOSAVE, ui_text("launcher.saves.autosave_name"), state_text(info),
                        info.state == ZSV_SLOT_VALID});
    for (int slot = t->slot_first; slot < t->slot_first + t->slot_count; slot++) {
        info = {};
        if (zsv_slot_info(store, slot, &info) == Z_OK && info.state != ZSV_SLOT_ABSENT)
            out->push_back({slot, ui_format("launcher.saves.slot_name", {std::to_string(slot - t->slot_first + 1)}),
                            state_text(info), info.state == ZSV_SLOT_VALID});
    }
    zsv_store_close(store);
    return true;
}

SaveFilesResult save_files_import(const ZsvTransfer *t, const std::string &program, const std::string &source,
                                  bool replace, bool game_runs) {
    SaveFilesResult r;
    Import in = {t, open_store(t, program), replace, game_runs, {}, {}};
    if (!in.store) {
        r.message = ui_text("launcher.saves.no_folder");
        return r;
    }
    const bool document = zp_is_document(source.c_str());
    std::error_code ec;
    const bool folder = !document && std::filesystem::is_directory(path_of_utf8(source), ec);
    std::vector<uint8_t> bytes;
    std::string why = "cannot read the file";
    int got = folder ? static_cast<int>(Z_OK) : read_chosen(source, kLargestFile, &bytes);
    bool readable = got == Z_OK;
    const ScratchFile copy(".tmp");
    if (readable && small_zip_is(bytes)) {
        why = "the .zip file is damaged";
        readable = import_packed(&in, bytes);
    } else if (readable) {
        if (document && !copy.fill(bytes))
            got = Z_ERROR_RANGE;
        const std::string path = document ? copy.path : source;
        if (got == Z_OK && is_slot_file(bytes))
            import_slot_file(&in, path, bytes, shown_name(source));
        else if (got == Z_OK)
            readable = import_card(&in, path, &why);
    }
    if (got == Z_ERROR_RANGE) {
        /* No room for the copy to work on: nothing is wrong with the file. */
        readable = true;
        in.tally.found = in.tally.unwritten = 1;
    }
    zsv_store_close(in.store);
    const Tally &tally = in.tally;
    r.in_use = tally.in_use;
    if (!readable) {
        r.message = ui_format("launcher.saves.import_unreadable", {why});
    } else if (tally.found == 0) {
        r.message = ui_text("launcher.saves.import_none");
    } else {
        r.message = ui_format("launcher.saves.imported", {std::to_string(tally.imported), std::to_string(tally.found)});
        const struct {
            int number;
            const char *key;
        } left_out[] = {{tally.in_use, "launcher.saves.import_busy"},
                        {tally.damaged, "launcher.saves.import_damaged"},
                        {tally.other, "launcher.saves.import_other"},
                        {tally.unnamed, "launcher.saves.import_unnamed"},
                        {tally.unwritten, "launcher.saves.import_unwritten"}};
        for (const auto &part : left_out)
            if (part.number)
                r.message += " " + ui_format(part.key, {std::to_string(part.number)});
        if (tally.held)
            r.message += std::string(" ") + ui_text("launcher.saves.import_running");
        r.good = tally.imported == tally.found;
    }
    if (readable && tally.checksum)
        r.message += std::string(" ") + ui_text("launcher.saves.checksum_mismatch");
    return r;
}

/* The target of an export into a card's formats: a path, or a document by way of a file of our own. A card image
 * that is there takes the saves in beside its own. */
class CardTarget {
  public:
    CardTarget(const std::string &target, bool card_image) : image(card_image) {
        if (!zp_is_document(target.c_str())) {
            path = shown = export_target(target, card_image, &image);
            return;
        }
        shown = shown_name(target);
        image = card_image || card_name(lower_case(shown));
        document_.reset(new Document(target));
        scratch_.reset(new ScratchFile(image ? ".ps2" : ".psu"));
        path = scratch_->path;
        /* Without knowing what is in the chosen file it is not written over. */
        ready = !image || (document_->readable && (document_->before.empty() || scratch_->fill(document_->before)));
    }
    /* Once the export has written path: Z_OK, Z_ERROR_IO or kTargetLost. */
    int deliver() {
        std::vector<uint8_t> bytes;
        if (!document_)
            return Z_OK;
        return read_whole(std::fopen(path.c_str(), "rb"), kLargestFile, &bytes) ? document_->put(bytes)
                                                                                : static_cast<int>(Z_ERROR_IO);
    }
    std::string path, shown;
    bool image = false, ready = true;

  private:
    std::unique_ptr<Document> document_;
    std::unique_ptr<ScratchFile> scratch_;
};

SaveFilesResult save_files_export(const ZsvTransfer *t, const std::string &program, int slot, const std::string &target,
                                  bool card_image, const std::string &main_pack) {
    SaveFilesResult r;
    ZsvStore *store = open_store(t, program);
    if (!store) {
        r.message = ui_text("launcher.saves.no_folder");
        return r;
    }
    int result = Z_ERROR_IO;
    std::string shown;
    if (slot == ZSV_SLOT_AUTOSAVE) {
        const bool named = zp_is_document(target.c_str()) || ends_with(lower_case(target), ".zsav");
        const std::string path = named ? target : free_name(target, ".zsav");
        std::vector<uint8_t> bytes;
        result = slot_file_bytes(store, slot, &bytes);
        if (result != Z_OK) {
            give_up(path);
            result = Z_ERROR_CORRUPT;
        } else {
            result = put(path, bytes);
        }
        shown = shown_name(path);
    } else {
        CardTarget to(target, card_image);
        if (to.ready)
            result = zsv_transfer_export(t, store, slot, to.path.c_str(),
                                         to.image ? ZSV_TRANSFER_IMAGE : ZSV_TRANSFER_PSU, main_pack.c_str());
        if (result == Z_OK)
            result = to.deliver();
        shown = to.shown;
    }
    zsv_store_close(store);
    r.good = result == Z_OK;
    r.message = r.good ? ui_format("launcher.saves.exported", {shown}) : export_error(result);
    return r;
}

SaveFilesResult save_files_export_all(const ZsvTransfer *t, const std::string &program, const std::string &target,
                                      const std::string &main_pack) {
    SaveFilesResult r;
    ZsvStore *store = open_store(t, program);
    if (!store) {
        r.message = ui_text("launcher.saves.no_folder");
        return r;
    }
    CardTarget to(target, true);
    int saves = 0, exported = 0, error = to.ready ? Z_OK : Z_ERROR_IO;
    for (int slot = t->slot_first; slot < t->slot_first + t->slot_count; slot++) {
        ZsvSlotInfo info = {};
        if (zsv_slot_info(store, slot, &info) != Z_OK || info.state == ZSV_SLOT_ABSENT ||
            info.state == ZSV_SLOT_OTHER_DATA_SET)
            continue;
        saves++;
        if (error == Z_ERROR_RANGE || !to.ready)
            continue; /* the card is full: the rest is only counted */
        const int result = zsv_transfer_export(t, store, slot, to.path.c_str(), ZSV_TRANSFER_IMAGE, main_pack.c_str());
        exported += result == Z_OK;
        if (result != Z_OK)
            error = result;
    }
    zsv_store_close(store);
    if (const int delivered = exported > 0 ? to.deliver() : static_cast<int>(Z_OK); delivered != Z_OK) {
        exported = 0;
        error = delivered;
    }
    r.good = exported > 0 && exported == saves;
    if (exported > 0)
        r.message =
            ui_format("launcher.saves.exported_all", {std::to_string(exported), std::to_string(saves), to.shown});
    if (!r.good)
        r.message += (exported > 0 ? " " : "") + std::string(exported > 0 && error == Z_ERROR_RANGE
                                                                 ? ui_text("launcher.saves.card_full_rest")
                                                                 : export_error(error));
    return r;
}

SaveFilesResult save_files_back_up(const ZsvTransfer *t, const std::string &program, const std::string &target) {
    SaveFilesResult r;
    ZsvStore *store = open_store(t, program);
    if (!store) {
        r.message = ui_text("launcher.saves.no_folder");
        return r;
    }
    const bool named = zp_is_document(target.c_str()) || ends_with(lower_case(target), ".zip");
    const std::string path = named ? target : free_name(target, ".zip");
    std::vector<int> slots = {ZSV_SLOT_AUTOSAVE};
    for (int slot = t->slot_first; slot < t->slot_first + t->slot_count; slot++)
        slots.push_back(slot);
    int saves = 0;
    std::vector<SmallZipFile> files;
    for (const int slot : slots) {
        ZsvSlotInfo info = {};
        if (zsv_slot_info(store, slot, &info) != Z_OK || info.state == ZSV_SLOT_ABSENT ||
            info.state == ZSV_SLOT_OTHER_DATA_SET)
            continue;
        saves++;
        SmallZipFile file;
        if (slot_file_bytes(store, slot, &file.bytes) != Z_OK)
            continue;
        /* The names of the saves folder, so that the .zip can also be unpacked into one by hand. */
        char name[32] = "autosave.zsav";
        if (slot != ZSV_SLOT_AUTOSAVE)
            std::snprintf(name, sizeof(name), "slot%03d.zsav", slot);
        file.name = name;
        files.push_back(std::move(file));
    }
    zsv_store_close(store);
    const int packed = static_cast<int>(files.size());
    std::vector<uint8_t> bytes;
    if (packed)
        bytes = small_zip_write(files);
    bool ok = !bytes.empty();
    int written = packed ? Z_ERROR_IO : Z_ERROR_CORRUPT;
    if (ok)
        written = put(path, bytes);
    else
        give_up(path);
    ok = written == Z_OK;
    r.good = ok && packed == saves;
    r.message =
        ok ? ui_format("launcher.saves.exported_all", {std::to_string(packed), std::to_string(saves), shown_name(path)})
           : std::string(export_error(written));
    if (ok && !r.good)
        r.message += std::string(" ") + export_error(Z_ERROR_CORRUPT);
    return r;
}
